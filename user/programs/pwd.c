#include <scene.h>

int main(void) {
    char path[SCENE_NAME_MAX];
    return getcwd(path, sizeof(path)) >= 0 && puts(path) == 0 ? 0 : 1;
}
