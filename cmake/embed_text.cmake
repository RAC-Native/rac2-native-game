# cmake -DIN=<file> -DOUT=<file.inc> -P embed_text.cmake: <file>'s text as a C++ raw string literal (cmake/msl.cmake).
file(READ ${IN} text)
file(WRITE ${OUT} "R\"rac2msl(${text})rac2msl\"\n")
