#include "fsa_device.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

typedef struct {
    uint8_t bytes[1024];
    size_t size;
    size_t limit;
} Sink;

static size_t capture(void *context, const uint8_t *bytes, size_t size)
{
    Sink *sink = context;
    if (size > 3)
        size = 3;
    if (size > sink->limit - sink->size)
        size = sink->limit - sink->size;
    memcpy(sink->bytes + sink->size, bytes, size);
    sink->size += size;
    return size;
}

static void check_bytes(Sink *sink, const void *expected, size_t size)
{
    CHECK(sink->size == size);
    CHECK(memcmp(sink->bytes, expected, size) == 0);
    sink->size = 0;
}

static unsigned receive(FsaCommandReader *reader, FsaCommand *command, const void *bytes, size_t size)
{
    const uint8_t *data = bytes;
    unsigned count = 0;
    for (size_t i = 0; i < size; ++i)
        if (fsa_receive_command(reader, data[i], command))
            ++count;
    return count;
}

static void test_writes(void)
{
    Sink sink = {.limit = sizeof(sink.bytes)};
    const FsaWriter writer = {capture, &sink};
    const float values[] = {1.25f, -2.0f, 0.25f};
    const char line[] = "samples:1.25,-2,0.25\n";
    CHECK(fsa_send_firewater(writer, "samples", values, 3));
    check_bytes(&sink, line, sizeof(line) - 1);
    const char unnamed[] = "1.25\n";
    CHECK(fsa_send_firewater(writer, NULL, values, 1));
    check_bytes(&sink, unnamed, sizeof(unnamed) - 1);
    const uint8_t binary[] = {
        0x00, 0x00, 0xa0, 0x3f, 0x00, 0x00, 0x00, 0xc0, 0x00, 0x00, 0x80, 0x3e, 0x00, 0x00, 0x80, 0x7f
    };
    CHECK(fsa_send_justfloat(writer, values, 3));
    check_bytes(&sink, binary, sizeof(binary));

    const uint8_t pixels[] = {0, '\n', 127, 255};
    const char image[] = "image:2,4,2,2,24\n\0\n\x7f\xff";
    CHECK(fsa_send_image(writer, FSA_FIREWATER, 2, 2, 2, FSA_GRAY8, pixels, sizeof(pixels)));
    check_bytes(&sink, image, sizeof(image) - 1);
    const uint8_t file_data[] = {0x89, 'P', 'N', 'G'};
    const uint8_t encoded_image[] = {
        0x02, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0x1c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x7f, 0x00, 0x00, 0x80, 0x7f, 0x89, 'P', 'N', 'G'
    };
    CHECK(fsa_send_image(writer, FSA_JUSTFLOAT, 2, -1, -1, FSA_PNG, file_data, sizeof(file_data)));
    check_bytes(&sink, encoded_image, sizeof(encoded_image));

    const uint8_t padded_rgb[] = {0xff, 0x00, 0x00, 0x00};
    CHECK(fsa_send_image(writer, FSA_JUSTFLOAT, 0, 1, 1, FSA_RGB888, padded_rgb, sizeof(padded_rgb)));
    CHECK(sink.size == 28 + sizeof(padded_rgb));
    sink.size = 0;
    CHECK(!fsa_send_image(writer, FSA_JUSTFLOAT, 0, 2, 2, FSA_GRAY8, pixels, 3));
    CHECK(!fsa_send_image(writer, FSA_JUSTFLOAT, 0, 2, 2, FSA_GRAY8, NULL, 4));
    CHECK(!fsa_send_firewater(writer, " IMAGE ", values, 3));
    CHECK(!fsa_send_justfloat(writer, values, 0));
    CHECK(!fsa_send_firewater(writer, NULL, (const float[]){1, NAN}, 2));
    CHECK(sink.size == 0);
    CHECK(fsa_send_raw(writer, pixels, sizeof(pixels)));
    check_bytes(&sink, pixels, sizeof(pixels));
    sink.limit = 2;
    CHECK(!fsa_send_raw(writer, pixels, sizeof(pixels)));
    CHECK(sink.size == 2);
}

static void test_reads(void)
{
    FsaCommandReader reader = {0};
    FsaCommand command;
    CHECK(receive(&reader, &command, "kp:1", 4) == 0);
    CHECK(receive(&reader, &command, ".25\r\n", 5) == 1);
    CHECK(command.parameter == FSA_PARAMETER_KP && command.write && command.value == 1.25f);
    CHECK(receive(&reader, &command, "switch:2\n", 9) == 0);
    CHECK(receive(&reader, &command, "get:switch\n", 11) == 1);
    CHECK(command.parameter == FSA_PARAMETER_SWITCH && !command.write);
    const uint8_t hex[] = {0xaa, 0x01, 0x00, 0x00, 0xa0, 0x3f, 0x55};
    CHECK(receive(&reader, &command, hex, 3) == 0);
    CHECK(receive(&reader, &command, hex + 3, sizeof(hex) - 3) == 1);
    CHECK(command.parameter == FSA_PARAMETER_KP && command.write && command.value == 1.25f);
    const uint8_t bad_hex[] = {0xaa, 0x01, 0x00, 0x00, 0x80, 0x7f, 0x55};
    CHECK(receive(&reader, &command, bad_hex, sizeof(bad_hex)) == 0);
    const uint8_t nul[] = {'k', 'p', ':', '1', 0, '2', '\n'};
    CHECK(receive(&reader, &command, nul, sizeof(nul)) == 0);
    char oversize[80];
    memset(oversize, 'x', sizeof(oversize));
    CHECK(receive(&reader, &command, oversize, sizeof(oversize)) == 0);
    CHECK(receive(&reader, &command, "\nswitch:1\n", 10) == 1);
    CHECK(command.parameter == FSA_PARAMETER_SWITCH && command.write && command.value == 1.0f);

    Sink sink = {.limit = sizeof(sink.bytes)};
    const FsaWriter writer = {capture, &sink};
    CHECK(fsa_send_parameter_value(writer, command.parameter, command.value));
    check_bytes(&sink, "switch:1\n", 9);
}

int main(void)
{
    test_writes();
    test_reads();
    return 0;
}
