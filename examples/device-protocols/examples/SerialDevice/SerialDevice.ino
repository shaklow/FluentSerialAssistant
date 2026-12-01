#include <fsa_device.h>

enum class Mode { FireWater, JustFloat, RawData };
constexpr Mode mode = Mode::FireWater;
constexpr uint32_t baudRate = 115200;

static float kp = 1.0f;
static float switchValue = 0.0f;
static FsaCommandReader commandReader{};
static uint8_t frame[16 * 8];
static uint32_t lastSample = 0;
static uint32_t lastImage = 0;

static size_t serialWrite(void *, const uint8_t *bytes, size_t size)
{
    return Serial.write(bytes, size);
}

static const FsaWriter writer{serialWrite, nullptr};

static void sendSample(uint32_t now)
{
    const float values[] = {kp, switchValue, float((now / 50) % 20)};
    if (mode == Mode::FireWater)
        fsa_send_firewater(writer, "samples", values, 3);
    else if (mode == Mode::JustFloat)
        fsa_send_justfloat(writer, values, 3);
}

void setup()
{
    Serial.begin(baudRate);
    for (size_t i = 0; i < sizeof(frame); ++i)
        frame[i] = uint8_t(i * 2);
}

void loop()
{
    const uint32_t now = millis();
    while (Serial.available() > 0) {
        FsaCommand command;
        if (!fsa_receive_command(&commandReader, uint8_t(Serial.read()), &command))
            continue;
        float &value = command.parameter == FSA_PARAMETER_KP ? kp : switchValue;
        if (command.write)
            value = command.value;

        if (mode == Mode::RawData)
            fsa_send_parameter_value(writer, command.parameter, value);
        else
            sendSample(now);
    }

    if (mode == Mode::RawData)
        return;
    if (now - lastSample >= 50) {
        lastSample = now;
        sendSample(now);
    }
    if (now - lastImage >= 1000) {
        lastImage = now;
        const auto protocol = mode == Mode::FireWater ? FSA_FIREWATER : FSA_JUSTFLOAT;
        fsa_send_image(writer, protocol, 0, 16, 8, FSA_GRAY8, frame, sizeof(frame));
    }
}
