// phal files. Each root is a directory the host keeps open. A path is walked from the root
// one component at a time with openat(O_NOFOLLOW), so no "..", absolute path or symlink can
// lead outside it, and there is no gap between checking a path and opening it. A read-only
// root may instead get its files from a callback (anqa_host_set_root_opener, ADR 0019),
// whole files or entries in a zip archive (ADR 0020).
#include "anqa_host.h"
#include "host_internal.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <new>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>
#include <unistd.h>

struct phal_file {
    int fd;
    bool readable;
    bool writable;
    uint64_t base = 0;     // a zip entry's data in fd
    int64_t length = -1;   // a zip entry's size; -1 for the whole of fd
    anqa::Inflater* zip = nullptr;  // a deflated entry
};

namespace anqa {

namespace {

constexpr int32_t kRootCount = 4;
// Root fds. File calls read them under the read lock until they hold their own fd for the
// path, so anqa_host_set_root can't close a root fd (and the kernel reuse its number) mid-call.
// pthread rather than std::shared_mutex: its lock calls can't throw back into a plugin.
pthread_rwlock_t g_roots_lock = PTHREAD_RWLOCK_INITIALIZER;
int g_roots[kRootCount] = {-1, -1, -1, -1};
// A root whose files come from a callback instead of a directory (its g_roots entry is -1).
struct Opener {
    anqa_root_open_fn fn;
    void* user;
};
Opener g_openers[kRootCount] = {};

struct RootReader {
    // EAGAIN (too many readers) is the only failure this static lock can give; wait it out.
    RootReader() {
        while (pthread_rwlock_rdlock(&g_roots_lock) == EAGAIN) sched_yield();
    }
    ~RootReader() { pthread_rwlock_unlock(&g_roots_lock); }
    RootReader(const RootReader&) = delete;
    RootReader& operator=(const RootReader&) = delete;
};

// The largest single read or write; bigger requests loop.
constexpr uint64_t kMaxChunk = 1u << 30;

bool read_only(int32_t root) { return root == PHAL_ROOT_DATA || root == PHAL_ROOT_IMPORTS; }

int error_from_errno(int e) {
    switch (e) {
    case ENOENT:
        return PHAL_ERR_NOT_FOUND;
    case ELOOP:
    case EACCES:
    case EPERM:
    case EROFS:
        return PHAL_ERR_DENIED;
    case ENOMEM:
    case EMFILE:  // out of file descriptors: a resource limit, not a storage error
    case ENFILE:
        return PHAL_ERR_NO_MEMORY;
    case ENOTDIR:
    case EISDIR:
    case ENAMETOOLONG:
    case EINVAL:
        return PHAL_ERR_INVALID;
    default:
        return PHAL_ERR_IO;
    }
}

// After openat(O_NOFOLLOW) fails: a symlink is refused, whatever errno the kernel chose.
int component_error(int dir, const char* name, int e) {
    struct stat st;
    if ((e == ELOOP || e == ENOTDIR) && fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
        S_ISLNK(st.st_mode))
        return PHAL_ERR_DENIED;
    return error_from_errno(e);
}

// PHAL_OK if `root` is a valid, set root; *fd is its directory, or -1 for an opener root.
// Callers hold g_roots_lock for reading.
int root_fd(int32_t root, int* fd) {
    if (root < 0 || root >= kRootCount) return PHAL_ERR_INVALID;
    *fd = g_roots[root];
    return *fd < 0 && !g_openers[root].fn ? PHAL_ERR_STATE : PHAL_OK;
}

// Checks a root-relative path: absolute paths and ".." are DENIED; empty, "." and backslash
// components are INVALID. "" (the root itself) passes only with allow_root.
int check_path(const char* path, bool allow_root) {
    if (!path) return PHAL_ERR_INVALID;
    if (path[0] == '/') return PHAL_ERR_DENIED;
    if (path[0] == '\0') return allow_root ? PHAL_OK : PHAL_ERR_INVALID;
    int result = PHAL_OK;
    for (const char* p = path;;) {
        const char* end = std::strchr(p, '/');
        const std::size_t len = end ? static_cast<std::size_t>(end - p) : std::strlen(p);
        if (len == 2 && p[0] == '.' && p[1] == '.') return PHAL_ERR_DENIED;
        if (len == 0 || len > NAME_MAX || (len == 1 && p[0] == '.') ||
            std::memchr(p, '\\', len))
            result = PHAL_ERR_INVALID;  // keep scanning: a later ".." is DENIED
        if (!end) return result;
        p = end + 1;
    }
}

// Opens directory `name` in `dir`, never through a symlink. With `create`, makes it first
// if it is missing. Returns the new fd or PHAL_ERR_*.
int open_dir_at(int dir, const char* name, bool create) {
    for (;;) {
        const int fd = openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd >= 0) return fd;
        const int e = errno;
        if (e == EINTR) continue;
        if (e == ENOENT && create) {
            create = false;  // one attempt; a second ENOENT is reported
            if (mkdirat(dir, name, 0777) == 0 || errno == EEXIST) continue;
            return error_from_errno(errno);
        }
        return component_error(dir, name, e);
    }
}

// Walks every component of `path` but the last and returns that directory's fd (the caller
// closes it). The last component is copied to `name`; it is "" for the empty path.
int open_parent(int root, const char* path, bool create, char (&name)[NAME_MAX + 1]) {
    // A fresh open, not dup(): a dup shares the directory read position, so a second
    // dir_list of the root would start at its end.
    int dir;
    do {
        dir = openat(root, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } while (dir < 0 && errno == EINTR);
    if (dir < 0) return error_from_errno(errno);
    for (const char* p = path;;) {
        const char* end = std::strchr(p, '/');
        const std::size_t len = end ? static_cast<std::size_t>(end - p) : std::strlen(p);
        std::memcpy(name, p, len);  // check_path limited len to NAME_MAX
        name[len] = '\0';
        if (!end) return dir;
        const int next = open_dir_at(dir, name, create);
        close(dir);
        if (next < 0) return next;
        dir = next;
        p = end + 1;
    }
}

// Opens the directory `path` names ("" is the root itself).
int open_dir(int root, const char* path, bool create) {
    char name[NAME_MAX + 1];
    const int parent = open_parent(root, path, create, name);
    if (parent < 0 || name[0] == '\0') return parent;
    const int dir = open_dir_at(parent, name, create);
    close(parent);
    return dir;
}

bool bad_range(uint64_t offset, uint64_t size) {
    return offset > static_cast<uint64_t>(INT64_MAX) ||
           size > static_cast<uint64_t>(INT64_MAX) - offset;
}

}  // namespace

int file_open(int32_t root, const char* path, uint32_t flags, phal_file** out) {
    if (!out) return PHAL_ERR_INVALID;
    *out = nullptr;
    RootReader hold;
    int rfd;
    int r = root_fd(root, &rfd);
    if (r != PHAL_OK) return r;
    if ((r = check_path(path, false)) != PHAL_OK) return r;
    const bool read = flags & PHAL_OPEN_READ;
    const bool write = flags & PHAL_OPEN_WRITE;
    if ((flags & ~(PHAL_OPEN_READ | PHAL_OPEN_WRITE | PHAL_OPEN_TRUNCATE)) ||
        !(flags & (PHAL_OPEN_READ | PHAL_OPEN_WRITE)) || ((flags & PHAL_OPEN_TRUNCATE) && !write))
        return PHAL_ERR_INVALID;
    if (write && read_only(root)) return PHAL_ERR_DENIED;

    int fd;
    anqa_root_file entry{-1, ANQA_FILE_WHOLE, 0, 0, 0};
    if (rfd < 0) {  // an opener root (read-only, so this is a read)
        r = g_openers[root].fn(g_openers[root].user, path, &entry);
        if (r != PHAL_OK) return r < 0 && r >= PHAL_ERR_DEVICE_LOST ? r : PHAL_ERR_IO;  // only PHAL_ERR_* out
        fd = entry.fd;
        if (fd < 0) return PHAL_ERR_IO;
    } else {
        char name[NAME_MAX + 1];
        const int dir = open_parent(rfd, path, false, name);
        if (dir < 0) return dir;
        // O_NONBLOCK so a FIFO can't block the open; it is refused just below.
        const int oflags = (!write ? O_RDONLY : (read ? O_RDWR : O_WRONLY) | O_CREAT) |
                           ((flags & PHAL_OPEN_TRUNCATE) ? O_TRUNC : 0) | O_NOFOLLOW | O_CLOEXEC |
                           O_NONBLOCK;
        do {
            fd = openat(dir, name, oflags, 0666);
        } while (fd < 0 && errno == EINTR);
        if (fd < 0) {
            r = component_error(dir, name, errno);
            close(dir);
            return r;
        }
        close(dir);
    }

    struct stat st;
    if (fstat(fd, &st) != 0) r = error_from_errno(errno);
    else if (S_ISDIR(st.st_mode)) r = PHAL_ERR_INVALID;
    else if (!S_ISREG(st.st_mode)) r = PHAL_ERR_DENIED;  // FIFOs, devices, sockets, pipes
    else if (rfd < 0 && (fcntl(fd, F_GETFL) & O_ACCMODE) == O_WRONLY) r = PHAL_ERR_DENIED;
    else if (entry.kind > ANQA_FILE_DEFLATED) r = PHAL_ERR_INVALID;
    else if (entry.kind != ANQA_FILE_WHOLE) {
        const uint64_t file = static_cast<uint64_t>(st.st_size);
        const uint64_t packed = entry.kind == ANQA_FILE_STORED ? entry.size : entry.packed_size;
        if ((entry.kind == ANQA_FILE_STORED && entry.packed_size != entry.size) || entry.offset > file ||
            packed > file - entry.offset || entry.size > static_cast<uint64_t>(INT64_MAX))
            r = PHAL_ERR_IO;  // a damaged archive
    }
    anqa::Inflater* zip = nullptr;
    if (r == PHAL_OK && entry.kind == ANQA_FILE_DEFLATED)
        r = inflater_new(fd, entry.offset, entry.packed_size, entry.size, &zip);
    if (r != PHAL_OK) {
        close(fd);
        return r;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    phal_file* f = new (std::nothrow) phal_file{fd, read, write};
    if (!f) {
        inflater_free(zip);
        close(fd);
        return PHAL_ERR_NO_MEMORY;
    }
    if (entry.kind != ANQA_FILE_WHOLE) {
        f->base = entry.offset;
        f->length = static_cast<int64_t>(entry.size);
        f->zip = zip;
    }
    *out = f;
    return PHAL_OK;
}

int64_t file_read_at(phal_file* f, uint64_t offset, void* buf, uint64_t size) {
    if (!f || (!buf && size) || bad_range(offset, size)) return PHAL_ERR_INVALID;
    if (!f->readable) return PHAL_ERR_DENIED;
    if (f->zip) return inflater_read(f->zip, offset, buf, size);
    if (f->length >= 0) {  // a stored entry: its bytes only
        const uint64_t length = static_cast<uint64_t>(f->length);
        size = offset >= length ? 0 : std::min(size, length - offset);
        offset += f->base;  // fits: base + length is within the file
    }
    uint64_t done = 0;
    while (done < size) {
        const ssize_t n = pread(f->fd, static_cast<char*>(buf) + done,
                                std::min(size - done, kMaxChunk), static_cast<off_t>(offset + done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return error_from_errno(errno);
        }
        if (n == 0) break;  // end of file
        done += static_cast<uint64_t>(n);
    }
    return static_cast<int64_t>(done);
}

int64_t file_write_at(phal_file* f, uint64_t offset, const void* buf, uint64_t size) {
    if (!f || (!buf && size) || bad_range(offset, size)) return PHAL_ERR_INVALID;
    if (!f->writable) return PHAL_ERR_DENIED;
    uint64_t done = 0;
    while (done < size) {
        const ssize_t n = pwrite(f->fd, static_cast<const char*>(buf) + done,
                                 std::min(size - done, kMaxChunk), static_cast<off_t>(offset + done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return error_from_errno(errno);
        }
        if (n == 0) return PHAL_ERR_IO;
        done += static_cast<uint64_t>(n);
    }
    return static_cast<int64_t>(done);
}

int64_t file_size(phal_file* f) {
    if (!f) return PHAL_ERR_INVALID;
    if (f->length >= 0) return f->length;
    struct stat st;
    if (fstat(f->fd, &st) != 0) return error_from_errno(errno);
    return static_cast<int64_t>(st.st_size);
}

void file_close(phal_file* f) {
    if (!f) return;
    inflater_free(f->zip);
    close(f->fd);  // not retried on EINTR: on Linux the fd is gone either way
    delete f;
}

int file_remove(int32_t root, const char* path) {
    RootReader hold;
    int rfd;
    int r = root_fd(root, &rfd);
    if (r != PHAL_OK) return r;
    if ((r = check_path(path, false)) != PHAL_OK) return r;
    if (read_only(root)) return PHAL_ERR_DENIED;
    char name[NAME_MAX + 1];
    const int dir = open_parent(rfd, path, false, name);
    if (dir < 0) return dir;
    struct stat st;
    if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) != 0) r = error_from_errno(errno);
    else if (S_ISDIR(st.st_mode)) r = PHAL_ERR_INVALID;  // files only
    else if (!S_ISREG(st.st_mode)) r = PHAL_ERR_DENIED;  // symlinks and special files
    else if (unlinkat(dir, name, 0) != 0) r = error_from_errno(errno);
    close(dir);
    return r;
}

int dir_create(int32_t root, const char* path) {
    RootReader hold;
    int rfd;
    int r = root_fd(root, &rfd);
    if (r != PHAL_OK) return r;
    if ((r = check_path(path, true)) != PHAL_OK) return r;
    if (read_only(root)) return PHAL_ERR_DENIED;
    const int dir = open_dir(rfd, path, true);
    if (dir < 0) return dir;
    close(dir);
    return PHAL_OK;
}

int dir_list(int32_t root, const char* path, phal_dir_fn fn, void* user) {
    int r;
    int dir;
    {
        RootReader hold;  // released before the callbacks, which may call file functions
        int rfd;
        if ((r = root_fd(root, &rfd)) != PHAL_OK) return r;
        if ((r = check_path(path, true)) != PHAL_OK) return r;
        if (!fn) return PHAL_ERR_INVALID;
        if (rfd < 0) return PHAL_ERR_UNSUPPORTED;  // an opener root has no listing
        dir = open_dir(rfd, path, false);
    }
    if (dir < 0) return dir;
    DIR* d = fdopendir(dir);
    if (!d) {
        r = error_from_errno(errno);
        close(dir);
        return r;
    }
    for (;;) {
        errno = 0;
        const dirent* entry = readdir(d);
        if (!entry) {
            if (errno != 0) r = error_from_errno(errno);
            break;
        }
        const char* name = entry->d_name;
        // Skips ".", ".." and names no file call accepts (e.g. with a backslash).
        if (check_path(name, false) != PHAL_OK) continue;
        unsigned char type = entry->d_type;
        if (type == DT_UNKNOWN) {  // the filesystem doesn't say; ask
            struct stat st;
            if (fstatat(dirfd(d), name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;  // gone meanwhile
            type = S_ISREG(st.st_mode) ? DT_REG : S_ISDIR(st.st_mode) ? DT_DIR : DT_UNKNOWN;
        }
        if (type != DT_REG && type != DT_DIR) continue;  // symlinks, special files
        if (fn(user, name, type == DT_DIR ? 1u : 0u) != 0) break;
    }
    closedir(d);
    return r;
}

}  // namespace anqa

extern "C" int anqa_host_set_root(int32_t root, const char* path) {
    if (root < 0 || root >= anqa::kRootCount) return PHAL_ERR_INVALID;
    int fd = -1;
    if (path) {
        do {
            fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        } while (fd < 0 && errno == EINTR);
        if (fd < 0) return anqa::error_from_errno(errno);
    }
    pthread_rwlock_wrlock(&anqa::g_roots_lock);  // waits for file calls using the old fd
    const int old = anqa::g_roots[root];
    anqa::g_roots[root] = fd;
    anqa::g_openers[root] = {};
    if (old >= 0) close(old);
    pthread_rwlock_unlock(&anqa::g_roots_lock);
    return PHAL_OK;
}

extern "C" int anqa_host_set_root_opener(int32_t root, anqa_root_open_fn fn, void* user) {
    if (root != PHAL_ROOT_DATA && root != PHAL_ROOT_IMPORTS) return PHAL_ERR_INVALID;
    pthread_rwlock_wrlock(&anqa::g_roots_lock);
    const int old = anqa::g_roots[root];
    anqa::g_roots[root] = -1;
    anqa::g_openers[root] = {fn, fn ? user : nullptr};
    if (old >= 0) close(old);
    pthread_rwlock_unlock(&anqa::g_roots_lock);
    return PHAL_OK;
}
