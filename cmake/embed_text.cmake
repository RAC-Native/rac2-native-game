# cmake -DIN=<file> -DOUT=<file.inc> -P embed_text.cmake: <file>'s text as a C++ raw string literal (cmake/metal_shaders.cmake).
file(READ ${IN} text)
file(WRITE ${OUT} "R\"rac2src(${text})rac2src\"\n")
