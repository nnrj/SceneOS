#include <transfer_tool.h>
#include <copy.h>

static int copy(const char *source, const char *target) {
    return copy_file(source, target, fs_revision(), 0);
}

int main(int argc, char **argv) {
    return transfer_tool(argc, argv, "cp", copy);
}
