.globl context_switch
.text
.align 4
context_switch:
  movl 4(%esp), %ecx
  movl 8(%esp), %edx
  
  movl 12(%esp), %eax // fp stuff
  fxsave (%eax)
  movl 16(%esp), %eax
  fxrstor (%eax)

  pushl %ebp
  pushl %ebx
  pushl %esi
  pushl %edi

  movl %esp, (%ecx) // saving old stack pointer
  movl %edx, %esp  // loading in new stack pointer

  popl %edi
  popl %esi
  popl %ebx
  popl %ebp
  ret
.globl first_context_switch
first_context_switch:
    movl 4(%esp), %edx

    movl 8(%esp), %eax // fp stuff
    fxrstor (%eax)

    // no need to do the first save

    movl %edx, %esp

    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

