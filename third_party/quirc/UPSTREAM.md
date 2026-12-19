# quirc

LumiSnap uses Daniel Beer's [quirc](https://github.com/dlbeer/quirc/tree/92ebeb5430247769c13c7836e6855fd75b75c850) to find and decode QR codes on the local device.

The six C source and header files are unchanged copies of the upstream `lib` directory at commit `92ebeb5430247769c13c7836e6855fd75b75c850`. The accompanying [ISC license](LICENSE) is the original license from that commit. Include it with each distribution of the program.

LumiSnap builds the library as C11 and links it into the executable. Its crop, scale and text conversion logic is in `qr_decode.cpp`.
