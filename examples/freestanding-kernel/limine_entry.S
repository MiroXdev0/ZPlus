.section .text
.balign 8
.global limine_requests_start_marker
limine_requests_start_marker:
    .quad 0xf6b8f4b39de7d1ae
    .quad 0xfab91a6940fcb9cf
    .quad 0x785c6ed015d3e316
    .quad 0x181e920a7852b9d9

.section .text
.balign 8
.global limine_base_revision
limine_base_revision:
    .quad 0xf9562b2d5c95a6c8
    .quad 0x6a7b384944536bdc
    .quad 0

.global limine_framebuffer_request
limine_framebuffer_request:
    .quad 0xc7b1dd30df4c8b88
    .quad 0x0a82e883a194f07b
    .quad 0x9d5827dcd881dd75
    .quad 0xa3148604f6fab11b
    .quad 0
    .quad 0

.section .text
.balign 8
.global limine_requests_end_marker
limine_requests_end_marker:
    .quad 0xadc0e0531bb10d03
    .quad 0x9572709f31764c62

.text
.balign 16
.global _start
_start:
    xorl %ebp, %ebp
    movq %cr4, %rax
    orq $0x600, %rax
    movq %rax, %cr4
    movw $0xe9, %dx
    movb $65, %al
    outb %al, %dx
    leaq limine_framebuffer_request(%rip), %rax
    movq 40(%rax), %rax
    testq %rax, %rax
    jz no_framebuffer
    movq 16(%rax), %rbx
    testq %rbx, %rbx
    jz no_framebuffer
    movq (%rbx), %rbx
    testq %rbx, %rbx
    jz no_framebuffer
    movq (%rbx), %rdi
    jmp call_kernel
no_framebuffer:
    xorl %edi, %edi
call_kernel:
    movw $0xe9, %dx
    movb $66, %al
    outb %al, %dx
    call kmain
    movw $0xe9, %dx
    movb $67, %al
    outb %al, %dx
halt_loop:
    cli
    hlt
    jmp halt_loop

.section .rodata
.balign 1
kernel_serial_message:
    .asciz "ZPlus Kernel: entry reached\nZPlus Kernel: serial initialized\nZPlus Kernel: boot successful\n"

.section .text
.balign 16
.global kernel_serial_report
kernel_serial_report:
    movw $0xe9, %dx
    movb $75, %al
    outb %al, %dx

    movw $0x3fb, %dx
    movb $128, %al
    outb %al, %dx
    movw $0x3f8, %dx
    movb $1, %al
    outb %al, %dx
    movw $0x3f9, %dx
    movb $0, %al
    outb %al, %dx
    movw $0x3fb, %dx
    movb $3, %al
    outb %al, %dx
    movw $0x3f9, %dx
    movb $0, %al
    outb %al, %dx
    movw $0x3fa, %dx
    movb $199, %al
    outb %al, %dx
    movw $0x3fb, %dx
    movb $11, %al
    outb %al, %dx

    leaq kernel_serial_message(%rip), %rsi
serial_message_loop:
    lodsb
    testb %al, %al
    jz serial_message_done
    movw $0x3f8, %dx
    outb %al, %dx
    jmp serial_message_loop
serial_message_done:
    ret
