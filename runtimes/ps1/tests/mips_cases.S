# Decoder and disassembler cases (#82): every instruction the PS1 decoder knows, assembled
# by clang (or written as .word where clang's MIPS I assembler can't, or for fields it
# would never emit). ps1_mips_test pairs each instruction line with its word in the binary
# (linked at 0x80010000) and checks disasm() against the line's text, or against the text
# after "# want:" when it has one. {pc}, {pc+0x10} and {pc-0x20} are the line's address plus
# or minus an offset. Only instruction lines and .word count: no labels, no other data.
    .set noreorder
    .set noat
    .text

# SPECIAL
    nop
    sll $t0, $t1, 4
    srl $v0, $a0, 31
    sra $s0, $s1, 1
    sllv $t0, $t1, $t2
    srlv $v0, $v1, $a0
    srav $s7, $t8, $t9
    jr $ra
    jalr $t9
    jalr $v0, $t9
    syscall
    .word 0x0000014c  # want: syscall 0x5
    break
    break 7  # want: break 0x1c00
    mfhi $v0
    mthi $a0
    mflo $v1
    mtlo $a1
    mult $a0, $a1
    multu $s0, $s1
    div $zero, $a0, $a1  # want: div $a0, $a1
    divu $zero, $t0, $t1  # want: divu $t0, $t1
    add $v0, $a0, $a1
    addu $sp, $sp, $t0
    sub $t0, $zero, $t1
    subu $k0, $k1, $gp
    and $v0, $v0, $at
    or $fp, $sp, $zero
    xor $a2, $a3, $t3
    nor $t4, $t5, $t6
    slt $v0, $s2, $s3
    sltu $v1, $s4, $s5

# REGIMM
    bltz $a0, . + 0x10  # want: bltz $a0, {pc+0x10}
    bgez $a0, . - 0x20  # want: bgez $a0, {pc-0x20}
    bltzal $s6, . + 8  # want: bltzal $s6, {pc+0x8}
    bgezal $s0, .  # want: bgezal $s0, {pc}

# Primary opcodes
    j 0x80010100
    jal 0x8fffff00
    beq $a0, $a1, . + 0x10  # want: beq $a0, $a1, {pc+0x10}
    bne $v0, $zero, . - 4  # want: bne $v0, $zero, {pc-0x4}
    blez $a0, . + 0x20000  # want: blez $a0, {pc+0x20000}
    bgtz $t7, . - 0x1fffc  # want: bgtz $t7, {pc-0x1fffc}
    addi $t0, $t1, -0x18
    addiu $sp, $sp, -0x8000
    slti $v0, $a0, 0x7fff
    sltiu $v0, $a0, -0x1
    andi $v0, $a0, 0xffff
    ori $at, $at, 0x8000
    xori $a0, $a0, 0x1
    lui $v0, 0x8001
    lb $v0, -0x8000($a0)
    lh $v1, 0x2($a1)
    lwl $t0, 0x3($a0)
    lw $ra, 0x14($sp)
    lbu $a0, 0x0($zero)
    lhu $t1, 0x7ffe($gp)
    lwr $t0, 0x0($a0)
    sb $zero, -0x1($s0)
    sh $a0, 0x10($v0)
    swl $t2, 0x7($t3)
    sw $ra, 0x10($sp)
    swr $t2, 0x4($t3)

# COP0
    mfc0 $v0, $12
    mtc0 $a0, $13
    .word 0x42000010  # want: rfe

# COP2, the GTE
    mfc2 $v0, $7
    .word 0x48421800  # want: cfc2 $v0, $3
    mtc2 $a0, $0
    .word 0x48c4f800  # want: ctc2 $a0, $31
    .word 0x49000003  # want: bc2f {pc+0x10}
    .word 0x4901ffff  # want: bc2t {pc}
    lwc2 $3, 0x4($a0)
    swc2 $31, -0x4($sp)
    # Commands: sf and lm vary; bits 20-24 (and in nclip 6-9 and 11-12) are ignored bits.
    .word 0x4a100001  # want: rtps sf=0 lm=0
    .word 0x4bf81bc6  # want: nclip sf=1 lm=0
    .word 0x4ac0040c  # want: op sf=0 lm=1
    .word 0x4b080410  # want: dpcs sf=1 lm=1
    .word 0x4b100011  # want: intpl sf=0 lm=0
    .word 0x4b380013  # want: ncds sf=1 lm=0
    .word 0x4b400414  # want: cdp sf=0 lm=1
    .word 0x4b680416  # want: ncdt sf=1 lm=1
    .word 0x4bb0001b  # want: nccs sf=0 lm=0
    .word 0x4bc8001c  # want: cc sf=1 lm=0
    .word 0x4be0041e  # want: ncs sf=0 lm=1
    .word 0x4a080420  # want: nct sf=1 lm=1
    .word 0x4a800028  # want: sqr sf=0 lm=0
    .word 0x4a980029  # want: dcpl sf=1 lm=0
    .word 0x4aa0042a  # want: dpct sf=0 lm=1
    .word 0x4ad8042d  # want: avsz3 sf=1 lm=1
    .word 0x4ae0002e  # want: avsz4 sf=0 lm=0
    .word 0x4b080030  # want: rtpt sf=1 lm=0
    .word 0x4bd0043d  # want: gpf sf=0 lm=1
    .word 0x4be8043e  # want: gpl sf=1 lm=1
    .word 0x4bf0003f  # want: ncct sf=0 lm=0
    .word 0x4a0b6412  # want: mvmva sf=1 mx=llm v=v2 cv=none lm=1
    .word 0x4a078012  # want: mvmva sf=0 mx=3 v=ir cv=tr lm=0
    .word 0x4a002012  # want: mvmva sf=0 mx=rt v=v0 cv=bk lm=0
    .word 0x4a0cc012  # want: mvmva sf=1 mx=lcm v=v1 cv=fc lm=0

# Coprocessors the PS1 doesn't have
    .word 0x44a01000  # want: cop1 0xa01000
    .word 0x4c000001  # want: cop3 0x1
    .word 0xc0830004  # want: lwc0 $3, 0x4($a0)
    .word 0xc4830004  # want: lwc1 $3, 0x4($a0)
    .word 0xcca50010  # want: lwc3 $5, 0x10($a1)
    .word 0xe3a1fff8  # want: swc0 $1, -0x8($sp)
    .word 0xe7a2fffc  # want: swc1 $2, -0x4($sp)
    .word 0xec020000  # want: swc3 $2, 0x0($zero)

# Unknown
    .word 0x0000003f  # want: .word 0x0000003f # unknown
