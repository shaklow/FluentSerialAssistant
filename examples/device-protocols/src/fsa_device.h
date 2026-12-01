#ifndef FSA_DEVICE_H
#define FSA_DEVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FSA_MAX_CHANNELS 32

/* Return the number of bytes written, or zero on failure. Short writes are retried. */
typedef size_t (*FsaWrite)(void *context, const uint8_t *bytes, size_t size);

typedef struct {
    FsaWrite write;
    void *context;
} FsaWriter;

typedef enum {
    FSA_FIREWATER,
    FSA_JUSTFLOAT
} FsaVofaProtocol;

typedef enum {
    FSA_RGB565 = 7,
    FSA_RGB888 = 13,
    FSA_GRAY8 = 24,
    FSA_JPEG = 27,
    FSA_PNG = 28,
    FSA_SVG = 34
} FsaImageFormat;

/* RawData forwards bytes unchanged. */
bool fsa_send_raw(FsaWriter writer, const void *bytes, size_t size);
bool fsa_send_firewater(FsaWriter writer, const char *label, const float *samples, size_t count);
bool fsa_send_justfloat(FsaWriter writer, const float *samples, size_t count);

/* Pixels or encoded file bytes are supplied by the caller. Formats follow the VOFA+ numbering. */
bool fsa_send_image(FsaWriter writer, FsaVofaProtocol protocol, int32_t id, int32_t width, int32_t height,
                    int32_t format, const void *bytes, size_t size);

typedef enum {
    FSA_PARAMETER_KP = 1,
    FSA_PARAMETER_SWITCH = 2
} FsaParameter;

typedef struct {
    FsaParameter parameter;
    bool write;
    float value;
} FsaCommand;

typedef struct {
    char line[64];
    uint8_t frame[7];
    uint8_t length;
    bool binary;
    bool discard_line;
} FsaCommandReader;

/* Initialize the reader with {0}. Feed each incoming byte. True means a complete command. */
bool fsa_receive_command(FsaCommandReader *reader, uint8_t byte, FsaCommand *command);

/* Report a parameter value as an LF-terminated key-value line. */
bool fsa_send_parameter_value(FsaWriter writer, FsaParameter parameter, float value);

#ifdef __cplusplus
}
#endif

#endif
