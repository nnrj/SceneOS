#include <automation.h>
#include <errno.h>
#include <string.h>

int ai_request(const void *message, size_t size, char reply[SCENE_REQUEST_MAX + 1],
        uint64_t deadline) {
    if (!message || !size || size > SCENE_REQUEST_MAX || !reply) {
        errno = SCENE_EINVAL;
        return -errno;
    }
    const int64_t server = service_pid(SCENE_SERVICE_AUTOMATION);
    if (server < 0) {
        return (int)server;
    }
    struct scene_request r = {.size = (uint32_t)size};
    memcpy(r.bytes, message, size);
    const int n = request_call((uint64_t)server, &r, deadline);
    if (n < 0) {
        return n;
    }
    if (!n || (unsigned)n > SCENE_REQUEST_MAX || r.sender != (uint64_t)server) {
        errno = SCENE_EIO;
        return -errno;
    }
    memcpy(reply, r.bytes, (size_t)n);
    reply[n] = 0;
    return n;
}
