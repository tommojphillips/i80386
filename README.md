# i386 i486 i586 i686 CPU 

Intel CPU Interpreter written from stratch in C without any external libraries. This project started out as an Intel 8086 CPU, then it progressed into a 80286 (no protected mode), that got boring because 286 adds nothing (oh wow 24 bit address bus, with 8086 style segmentation.. yeah NOPE).. I wanted 32bit instructions so i could work in a flat address space. I started implementing the i80386 with protected mode, now its going to be powering an even bigger project, which requires i686 support. WIP.

Passes **some** hardware-generated i80386 **real mode** single step tests
  - See: [SingleStepTests/80386](https://github.com/SingleStepTests/80386) (v1_real_mode)

You can run the tests yourself using the test program 
  - See: [I80386 Test](https://github.com/tommojphillips/i80386_test)
