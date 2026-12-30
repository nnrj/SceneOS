/* Host-built first generation. The same concatenated source is installed
 * as /share/cc.c. Guest builds obtain their imports from scene-c@1. */
#include <scene.h>
#include <string.h>

#include "../compiler/lexer.c"
#include "../compiler/preprocess.c"
#include "../compiler/amd64.c"
#include "../compiler/expression.c"
#include "../compiler/declaration.c"
#include "../compiler/elf.c"
#include "../compiler/object.c"
#include "../compiler/assembler.c"
#include "../compiler/macros.c"
#include "../compiler/kernel.c"
#include "../compiler/driver.c"
