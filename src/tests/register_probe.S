/* Keep distinct worker values live across a hardware interrupt and compare
 * both register images after this stack resumes. Return 1 on success. */
.text
.globl register_probe
register_probe:
    pushal
    movl 36(%esp), %eax
    leal 1(%eax), %ebx
    leal 2(%eax), %ecx
    leal 3(%eax), %edx
    leal 4(%eax), %esi
    leal 5(%eax), %edi
    leal 6(%eax), %ebp
    cmpl $2, %eax
    pushal
    pushfl
    hlt
    pushfl
    pushal
    /* New image, new flags, old flags, old image. Normalize saved ESP. */
    addl $40, 12(%esp)
    movl 32(%esp), %eax
    cmpl 36(%esp), %eax
    jne 1f
    testl $0x200, %eax
    jz 1f
    movl %esp, %esi
    leal 40(%esp), %edi
    movl $8, %ecx
    repe cmpsl
    jne 1f
    movl $1, 100(%esp)
    jmp 2f
1:  movl $0, 100(%esp)
2:  addl $72, %esp
    popal
    ret
/* Record the caller's ESP before the worker entry prologue changes it. */
.globl alignment_worker
alignment_worker:
    leal 4(%esp), %eax
    movl %eax, 4(%esp)
    jmp check_alignment
.section .note.GNU-stack,"",@progbits
