#include <transfer_tool.h>

int main(int argc, char **argv) {
    return transfer_tool(argc, argv, "mv", rename);
}
