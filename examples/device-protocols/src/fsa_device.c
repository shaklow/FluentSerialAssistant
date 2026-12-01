#include "fsa_device.h"

#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if CHAR_BIT != 8 || FLT_RADIX != 2 || FLT_MANT_DIG != 24 || FLT_MAX_EXP != 128
#error "This library requires 8-bit bytes and an IEEE 754 Float32 float."
#endif
typedef char FsaFloatSizeCheck[sizeof(float) == sizeof(uint32_t) ? 1 : -1];

static const uint32_t justfloat_tail = UINT32_C(0x7f800000);

static void write_le32(uint8_t *out, uint32_t value)
{
    for (size_t i = 0; i < 4; ++i)
        out[i] = (uint8_t)(value >> (8 * i));
}

static void write_float(uint8_t *out, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    write_le32(out, bits);
}

static float read_float(const uint8_t *bytes)
{
    uint32_t bits = 0;
    for (size_t i = 0; i < 4; ++i)
        bits |= (uint32_t)bytes[i] << (8 * i);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

bool fsa_send_raw(FsaWriter writer, const void *bytes, size_t size)
{
    if (!writer.write || (!bytes && size != 0))
        return false;
    const uint8_t *data = bytes;
    while (size != 0) {
        const size_t written = writer.write(writer.context, data, size);
        if (written == 0 || written > size)
            return false;
        data += written;
        size -= written;
    }
    return true;
}

static bool firewater_label(const char *label, size_t *length)
{
    *length = 0;
    if (!label)
        return true;
    for (const char *c = label; *c; ++c) {
        if (*c == ':' || *c == ',' || (unsigned char)*c < 32 || *length == 32)
            return false;
        ++*length;
    }
    /* "image" is reserved by the receiver, including case and surrounding blanks. */
    while (*label == ' ')
        ++label;
    const char *end = label + strlen(label);
    while (end > label && end[-1] == ' ')
        --end;
    if (end - label != 5)
        return true;
    const char reserved[] = "image";
    for (size_t i = 0; i < 5; ++i) {
        const char c = label[i] >= 'A' && label[i] <= 'Z' ? (char)(label[i] - 'A' + 'a') : label[i];
        if (c != reserved[i])
            return true;
    }
    return false;
}

bool fsa_send_firewater(FsaWriter writer, const char *label, const float *samples, size_t count)
{
    size_t used;
    if (!samples || count == 0 || count > FSA_MAX_CHANNELS || !firewater_label(label, &used))
        return false;
    char frame[32 + 1 + FSA_MAX_CHANNELS * 18 + 1];
    if (used) {
        memcpy(frame, label, used);
        frame[used++] = ':';
    }
    for (size_t i = 0; i < count; ++i) {
        if (!isfinite(samples[i]))
            return false;
        if (i)
            frame[used++] = ',';
        const int length = snprintf(frame + used, sizeof(frame) - used, "%.9g", (double)samples[i]);
        if (length < 1 || (size_t)length >= sizeof(frame) - used ||
            strspn(frame + used, "+-0123456789.eE") != (size_t)length)
            return false;
        used += (size_t)length;
    }
    frame[used++] = '\n';
    return fsa_send_raw(writer, frame, used);
}

bool fsa_send_justfloat(FsaWriter writer, const float *samples, size_t count)
{
    if (!samples || count == 0 || count > FSA_MAX_CHANNELS)
        return false;
    uint8_t frame[4 * (FSA_MAX_CHANNELS + 1)];
    for (size_t i = 0; i < count; ++i) {
        if (!isfinite(samples[i]))
            return false;
        write_float(frame + 4 * i, samples[i]);
    }
    write_le32(frame + 4 * count, justfloat_tail);
    return fsa_send_raw(writer, frame, 4 * (count + 1));
}

static bool image_size_valid(int32_t width, int32_t height, int32_t format, size_t size)
{
    if (format < 1 || format > FSA_SVG || size == 0 || size > UINT32_C(16777216))
        return false;
    const bool file = format >= 25;
    if ((width < 1 && !(file && width == -1)) || (height < 1 && !(file && height == -1)) ||
        width > 4096 || height > 4096 ||
        (width > 0 && height > 0 && (uint32_t)width * (uint32_t)height > UINT32_C(4194304)))
        return false;
    if (file)
        return true;

    static const uint8_t bits_per_pixel[] = {
        1, 1, 8, 32, 32, 32, 16, 24, 24, 24, 16, 24, 24, 16, 16, 32, 32, 32, 32, 32, 32, 32, 8, 8
    };
    const uint32_t packed = ((uint32_t)width * bits_per_pixel[format - 1] + 7) / 8;
    const uint32_t padded = (packed + 3) & ~UINT32_C(3);
    return size == packed * (uint32_t)height || size == padded * (uint32_t)height;
}

bool fsa_send_image(FsaWriter writer, FsaVofaProtocol protocol, int32_t id, int32_t width, int32_t height,
                    int32_t format, const void *bytes, size_t size)
{
    if (!bytes || id < 0 || !image_size_valid(width, height, format, size))
        return false;
    if (protocol == FSA_FIREWATER) {
        char header[80];
        const int length = snprintf(header, sizeof(header),
                                    "image:%" PRId32 ",%" PRIu32 ",%" PRId32 ",%" PRId32 ",%" PRId32 "\n",
                                    id, (uint32_t)size, width, height, format);
        return length > 0 && (size_t)length < sizeof(header) && fsa_send_raw(writer, header, (size_t)length) &&
               fsa_send_raw(writer, bytes, size);
    }
    if (protocol == FSA_JUSTFLOAT) {
        const uint32_t fields[] = {
            (uint32_t)id, (uint32_t)size, (uint32_t)width, (uint32_t)height, (uint32_t)format,
            justfloat_tail, justfloat_tail
        };
        uint8_t header[4 * (sizeof(fields) / sizeof(fields[0]))];
        for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
            write_le32(header + 4 * i, fields[i]);
        return fsa_send_raw(writer, header, sizeof(header)) && fsa_send_raw(writer, bytes, size);
    }
    return false;
}

static const char *parameter_name(FsaParameter parameter)
{
    switch (parameter) {
    case FSA_PARAMETER_KP:
        return "kp";
    case FSA_PARAMETER_SWITCH:
        return "switch";
    }
    return NULL;
}

static bool parameter_value_valid(FsaParameter parameter, float value)
{
    return parameter_name(parameter) && isfinite(value) &&
           (parameter != FSA_PARAMETER_SWITCH || value == 0.0f || value == 1.0f);
}

static bool parse_text_command(const char *line, FsaCommand *command)
{
    if (strcmp(line, "get:kp") == 0 || strcmp(line, "get:switch") == 0) {
        command->parameter = line[4] == 'k' ? FSA_PARAMETER_KP : FSA_PARAMETER_SWITCH;
        command->write = false;
        command->value = 0;
        return true;
    }

    FsaParameter parameter;
    const char *value_text;
    if (strncmp(line, "kp:", 3) == 0) {
        parameter = FSA_PARAMETER_KP;
        value_text = line + 3;
    } else if (strncmp(line, "switch:", 7) == 0) {
        parameter = FSA_PARAMETER_SWITCH;
        value_text = line + 7;
    } else {
        return false;
    }
    if (value_text[strspn(value_text, "+-0123456789.eE")] != '\0')
        return false;
    char *end;
    errno = 0;
    const float value = strtof(value_text, &end);
    if (end == value_text || *end || (errno == ERANGE && value == 0) || !parameter_value_valid(parameter, value))
        return false;
    *command = (FsaCommand){parameter, true, value};
    return true;
}

bool fsa_receive_command(FsaCommandReader *reader, uint8_t byte, FsaCommand *command)
{
    if (!reader || !command)
        return false;
    if (reader->length == 0 && !reader->discard_line && byte == 0xaa)
        reader->binary = true;
    if (reader->binary) {
        reader->frame[reader->length++] = byte;
        if (reader->length < sizeof(reader->frame))
            return false;
        reader->length = 0;
        reader->binary = false;
        const FsaParameter parameter = (FsaParameter)reader->frame[1];
        const float value = read_float(reader->frame + 2);
        if (reader->frame[6] != 0x55 || !parameter_value_valid(parameter, value))
            return false;
        *command = (FsaCommand){parameter, true, value};
        return true;
    }
    if (byte == '\n') {
        while (reader->length && reader->line[reader->length - 1] == '\r')
            --reader->length;
        reader->line[reader->length] = '\0';
        const bool complete = !reader->discard_line && parse_text_command(reader->line, command);
        reader->length = 0;
        reader->discard_line = false;
        return complete;
    }
    if (!reader->discard_line) {
        if (reader->length == sizeof(reader->line) - 1 || (byte != '\r' && (byte < 32 || byte > 126)))
            reader->discard_line = true;
        else
            reader->line[reader->length++] = (char)byte;
    }
    return false;
}

bool fsa_send_parameter_value(FsaWriter writer, FsaParameter parameter, float value)
{
    if (!parameter_value_valid(parameter, value))
        return false;
    return fsa_send_firewater(writer, parameter_name(parameter), &value, 1);
}
