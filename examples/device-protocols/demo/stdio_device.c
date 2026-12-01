#include "fsa_device.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static size_t write_stdout(void *context, const uint8_t *bytes, size_t size)
{
    return fwrite(bytes, 1, size, context);
}

static bool send_state(FsaWriter writer, FsaVofaProtocol protocol, float kp, float enabled)
{
    const float values[] = {kp, enabled, 2.5f};
    return protocol == FSA_FIREWATER ? fsa_send_firewater(writer, "samples", values, 3)
                                    : fsa_send_justfloat(writer, values, 3);
}

int main(int argc, char **argv)
{
    const char *mode = argc == 2 ? argv[1] : "";
    const bool raw = strcmp(mode, "raw") == 0;
    const bool firewater = strcmp(mode, "firewater") == 0;
    if (!raw && !firewater && strcmp(mode, "justfloat") != 0) {
        fprintf(stderr, "Usage: %s firewater|justfloat|raw\n", argv[0]);
        return 2;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) < 0 || _setmode(_fileno(stdout), _O_BINARY) < 0)
        return 1;
#endif
    const FsaWriter writer = {write_stdout, stdout};
    const FsaVofaProtocol protocol = firewater ? FSA_FIREWATER : FSA_JUSTFLOAT;
    FsaCommandReader reader = {0};
    float kp = 1.0f;
    float enabled = 0.0f;
    if (!raw) {
        const uint8_t pixels[] = {0, 10, 127, 255};
        if (!send_state(writer, protocol, kp, enabled) ||
            !fsa_send_image(writer, protocol, 0, 2, 2, FSA_GRAY8, pixels, sizeof(pixels)) ||
            fflush(stdout) != 0)
            return 1;
    }

    int byte;
    while ((byte = getchar()) != EOF) {
        FsaCommand command;
        if (!fsa_receive_command(&reader, (uint8_t)byte, &command))
            continue;
        float *value = command.parameter == FSA_PARAMETER_KP ? &kp : &enabled;
        if (command.write)
            *value = command.value;
        const bool ok = raw ? fsa_send_parameter_value(writer, command.parameter, *value)
                            : send_state(writer, protocol, kp, enabled);
        if (!ok || fflush(stdout) != 0)
            return 1;
    }
    return ferror(stdin) ? 1 : 0;
}
