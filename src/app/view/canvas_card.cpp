#include "app/view/canvas_card.h"

#include "app/core/app_i18n.h"
#include "app/core/hex_utils.h"
#include "app/core/seekfree_protocol.h"
#include "app/core/text_encoding.h"
#include "app/view/fluent_tooltip_helper.h"
#include "app/view/muted_text.h"

#include <FluentQtWidgets/FluentQtWidgets.h>
#include <QtCore/QJsonArray>
#include <QtCore/QRegularExpression>
#include <QtCore/QScopedValueRollback>
#include <QtCore/QSignalBlocker>
#include <QtCore/QtEndian>
#include <QtGui/QFontDatabase>
#include <QtGui/QImage>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QTextCursor>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

using namespace FluentQt;

namespace {

using Kind = CanvasCard::Kind;
constexpr int CanvasLimit = 4096;
constexpr int CardSizeLimit = 1600;
constexpr int Grid = 8;
constexpr int PlotFrameRate = 25;
constexpr double LevelLimit = 1e12;
constexpr double ParameterLimit = std::numeric_limits<float>::max();
constexpr double SmallestStep = 0.000001;
constexpr auto ParameterMode = "seekFreeParameter";
constexpr auto TextTemplateMode = "textTemplate";
constexpr auto HexTemplateMode = "hexTemplate";
constexpr std::array KindKeys{
    std::pair{Kind::Waveform, "waveform"}, std::pair{Kind::Value, "value"},     std::pair{Kind::Level, "level"},
    std::pair{Kind::RawData, "rawData"},   std::pair{Kind::Command, "command"}, std::pair{Kind::Parameter, "parameter"},
    std::pair{Kind::Switch, "switch"},     std::pair{Kind::Image, "image"},     std::pair{Kind::Attitude, "attitude"}};

bool usesChannels(Kind kind) { return kind == Kind::Waveform || kind == Kind::Value || kind == Kind::Level; }

bool takesParameterTemplate(Kind kind) { return kind == Kind::Parameter || kind == Kind::Switch; }

QString renderTextTemplate(const QString &pattern, double value)
{
    // Interpret only the numeric placeholders and escapes used by these commands.
    static const QRegularExpression tokens(QStringLiteral(R"(%(?:%|d|(?:\.([0-9]{1,2}))?f)?|\\[\\nrt])"));
    QString output;
    qsizetype next = 0;
    bool hasValue = false;
    auto matches = tokens.globalMatch(pattern);
    while (matches.hasNext()) {
        const auto match = matches.next();
        output.append(QStringView(pattern).sliced(next, match.capturedStart() - next));
        next = match.capturedEnd();
        const auto token = match.capturedView();
        if (token == u"%")
            return {};
        if (token == u"%%") {
            output.append(u'%');
        } else if (token.front() == u'\\') {
            const QChar escaped = token.at(1);
            output.append(escaped == u'n' ? u'\n' : escaped == u'r' ? u'\r' : escaped == u't' ? u'\t' : u'\\');
        } else if (token == u"%d") {
            output.append(QString::number(std::trunc(value), 'f', 0));
            hasValue = true;
        } else {
            const int precision = match.hasCaptured(1) ? match.captured(1).toInt() : 6;
            if (precision > 16)
                return {};
            output.append(QString::number(value, 'f', precision));
            hasValue = true;
        }
    }
    if (!hasValue)
        return {};
    output.append(QStringView(pattern).sliced(next));
    return output;
}

QString renderHexTemplate(const QString &pattern, double value)
{
    if (!pattern.contains(QLatin1String("%%")))
        return {};
    const float number = float(value);
    quint32 bits;
    std::memcpy(&bits, &number, sizeof(bits));
    char bytes[sizeof(bits)];
    qToLittleEndian(bits, bytes);
    QString output = pattern;
    output.replace(QLatin1String("%%"), QString::fromLatin1(QByteArray(bytes, sizeof(bytes)).toHex()));
    return output;
}

QString parameterTemplateError(const QString &mode, const QString &text, const QString &hex)
{
    if (mode == QLatin1String(TextTemplateMode) && renderTextTemplate(text, 0.0).isEmpty())
        return AppI18n::text("文本模板需包含有效的数值占位符，例如 %f、%.2f 或 %d。");
    if (mode == QLatin1String(HexTemplateMode)) {
        const QString sample = renderHexTemplate(hex, 0.0);
        if (sample.isEmpty())
            return AppI18n::text("HEX 模板需包含 %% 数值占位符。");
        if (!parseHexPayload(sample).ok)
            return AppI18n::text("HEX 输入无效");
    }
    return {};
}

ComboBox *lineEndingEditor(const QString &selected, QWidget *parent)
{
    auto *ending = new ComboBox(parent);
    ending->setObjectName(QStringLiteral("canvasOutputEnding"));
    ending->addItem(AppI18n::text("无"), {}, QStringLiteral("none"));
    for (const auto &key : {QStringLiteral("LF"), QStringLiteral("CR"), QStringLiteral("CRLF")})
        ending->addItem(key, {}, key.toLower());
    ending->setCurrentIndex(qMax(0, ending->findData(selected)));
    return ending;
}

QStringList channelList(const QStringList &entries, int limit)
{
    QStringList channels;
    for (const auto &entry : entries) {
        const QString name = entry.trimmed().toUpper();
        if (!name.isEmpty() && !channels.contains(name))
            channels.append(name);
        if (channels.size() == limit)
            break;
    }
    return channels;
}

QList<CheckBox *> waveformChannelChecks(QWidget *parent, int channelCount, const QStringList &selected)
{
    QStringList names;
    for (int channel = 1; channel <= channelCount; ++channel)
        names.append(QStringLiteral("CH%1").arg(channel));
    for (const auto &name : selected) {
        if (!names.contains(name))
            names.append(name);
    }

    auto *grid = new QGridLayout(parent);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(5);
    QList<CheckBox *> checks;
    for (int i = 0; i < names.size(); ++i) {
        const auto &name = names.at(i);
        auto *check = new CheckBox(name, parent);
        check->setObjectName(QStringLiteral("canvasWaveformChannel%1").arg(name));
        check->setChecked(selected.contains(name));
        grid->addWidget(check, i / 4, i % 4);
        checks.append(check);
    }
    return checks;
}

int snap(int value) { return qRound(double(value) / Grid) * Grid; }

} // namespace

class CanvasAttitudeView : public QWidget
{
  public:
    explicit CanvasAttitudeView(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("canvasAttitudeView"));
        setAccessibleName(AppI18n::text("3D 姿态"));
        setMinimumHeight(112);
    }

    void setAttitude(const std::optional<QQuaternion> &attitude)
    {
        if (m_attitude == attitude)
            return;
        m_attitude = attitude;
        setProperty("rotation", attitude ? QVariant::fromValue(*attitude) : QVariant());
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), palette().alternateBase());
        if (!m_attitude) {
            painter.setPen(palette().text().color());
            painter.drawText(rect().adjusted(6, 6, -6, -6), Qt::AlignCenter | Qt::TextWordWrap,
                             AppI18n::text("等待姿态通道数据"));
            return;
        }

        const float scale = qMin(width(), height()) * 0.25f;
        const QPointF center = QRectF(rect()).center();
        const QVector3D right(0.866f, -0.5f, 0);
        const QVector3D up(0.177f, 0.306f, 0.935f);
        const QVector3D toward = QVector3D::crossProduct(right, up);
        const auto project = [&](const QVector3D &point) {
            return center + QPointF(QVector3D::dotProduct(point, right), -QVector3D::dotProduct(point, up)) * scale;
        };
        constexpr std::array<QVector3D, 8> corners{{{-1.35f, -0.8f, -0.38f},
                                                    {1.35f, -0.8f, -0.38f},
                                                    {1.35f, 0.8f, -0.38f},
                                                    {-1.35f, 0.8f, -0.38f},
                                                    {-1.35f, -0.8f, 0.38f},
                                                    {1.35f, -0.8f, 0.38f},
                                                    {1.35f, 0.8f, 0.38f},
                                                    {-1.35f, 0.8f, 0.38f}}};
        constexpr std::array<std::array<int, 4>, 6> faces{
            {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {3, 2, 6, 7}, {0, 3, 7, 4}, {1, 2, 6, 5}}};
        const std::array colors{QColor(48, 91, 144),  QColor(79, 156, 235), QColor(39, 131, 110),
                                QColor(72, 167, 138), QColor(142, 69, 76),  QColor(217, 103, 100)};
        std::array<QVector3D, 8> rotated;
        for (size_t i = 0; i < corners.size(); ++i)
            rotated[i] = m_attitude->rotatedVector(corners[i]);
        struct Face
        {
            QPolygonF points;
            QColor color;
            float depth = 0;
        };
        std::array<Face, faces.size()> polygons;
        for (size_t i = 0; i < faces.size(); ++i) {
            auto &polygon = polygons[i];
            polygon.color = colors[i];
            for (const int index : faces[i]) {
                polygon.points.append(project(rotated[index]));
                polygon.depth += QVector3D::dotProduct(rotated[index], toward);
            }
        }
        std::sort(polygons.begin(), polygons.end(), [](const Face &a, const Face &b) { return a.depth < b.depth; });
        painter.setPen(QPen(QColor(28, 42, 57), 1.2));
        for (const auto &polygon : polygons) {
            painter.setBrush(polygon.color);
            painter.drawPolygon(polygon.points);
        }

        const std::array axes{QVector3D(1.82f, 0, 0), QVector3D(0, 1.4f, 0), QVector3D(0, 0, 1.1f)};
        const std::array axisColors{QColor(231, 109, 106), QColor(82, 193, 154), QColor(101, 174, 248)};
        const auto labels = QStringLiteral("XYZ");
        for (size_t i = 0; i < axes.size(); ++i) {
            const QPointF tip = project(m_attitude->rotatedVector(axes[i]));
            const QPointF base = project(m_attitude->rotatedVector(axes[i] * 0.75f));
            painter.setPen(QPen(axisColors[i], 2));
            painter.drawLine(base, tip);
            painter.drawText(tip + QPointF(3, -4), labels.mid(qsizetype(i), 1));
        }
    }

  private:
    std::optional<QQuaternion> m_attitude;
};

class CanvasImageView : public QWidget
{
  public:
    explicit CanvasImageView(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("canvasImageView"));
        setMinimumHeight(112);
        setAccessibleName(AppI18n::text("图像"));
    }

    void setFrame(const QImage &frame, const QString &waitingText)
    {
        if (m_frame.cacheKey() == frame.cacheKey() && m_waitingText == waitingText)
            return;
        m_frame = frame;
        m_waitingText = waitingText;
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(24, 27, 32));
        if (m_frame.isNull()) {
            painter.setPen(QColor(180, 185, 195));
            painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, m_waitingText);
            return;
        }
        const QSize target = m_frame.size().scaled(size(), Qt::KeepAspectRatio);
        const QPoint origin((width() - target.width()) / 2, (height() - target.height()) / 2);
        painter.drawImage(QRect(origin, target), m_frame);
    }

  private:
    QImage m_frame;
    QString m_waitingText;
};

QString CanvasCard::kindTitle(Kind kind)
{
    switch (kind) {
    case Kind::Waveform:
        return AppI18n::text("波形");
    case Kind::Value:
        return AppI18n::text("数值");
    case Kind::Level:
        return AppI18n::text("量程条");
    case Kind::RawData:
        return AppI18n::text("原始数据");
    case Kind::Command:
        return AppI18n::text("发送按钮");
    case Kind::Parameter:
        return AppI18n::text("数值调节");
    case Kind::Switch:
        return AppI18n::text("开关");
    case Kind::Image:
        return AppI18n::text("图像");
    case Kind::Attitude:
        return AppI18n::text("3D 姿态");
    }
    return {};
}

std::optional<CanvasCard::Kind> CanvasCard::kindFromKey(const QString &key)
{
    for (const auto &[kind, name] : KindKeys) {
        if (key == QLatin1String(name))
            return kind;
    }
    return std::nullopt;
}

CanvasCard::CanvasCard(Kind kind, QWidget *parent, bool seekFreeActive)
    : SimpleCardWidget(parent), m_kind(kind), m_seekFreeActive(seekFreeActive)
{
    if (takesParameterTemplate(kind))
        m_mode = QString::fromLatin1(seekFreeActive ? ParameterMode : TextTemplateMode);
    setObjectName(QStringLiteral("canvasCard"));
    setBorderRadius(8);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 7, 10, 7);
    layout->setSpacing(4);
    m_header = new QWidget(this);
    m_header->setObjectName(QStringLiteral("canvasCardHeader"));
    auto *headerLayout = new QHBoxLayout(m_header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(2);
    m_caption = new StrongBodyLabel(m_header);
    m_caption->setTextFormat(Qt::PlainText);
    m_caption->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_caption->setAttribute(Qt::WA_TransparentForMouseEvents);
    headerLayout->addWidget(m_caption, 1);
    m_settings = new TransparentToolButton(icon(FluentIcon::Setting), m_header);
    m_remove = new TransparentToolButton(icon(FluentIcon::Close), m_header);
    m_settings->setObjectName(QStringLiteral("canvasCardSettings"));
    m_remove->setObjectName(QStringLiteral("canvasCardRemove"));
    m_settings->setAccessibleName(AppI18n::text("配置控件"));
    m_remove->setAccessibleName(AppI18n::text("移除控件"));
    if (takesParameterTemplate(kind))
        m_settings->setFocusPolicy(Qt::TabFocus);
    for (auto *button : {m_settings, m_remove}) {
        button->setFixedSize(28, 28);
        button->setIconSize(QSize(14, 14));
        AppUi::setFluentToolTip(button, button->accessibleName());
        headerLayout->addWidget(button);
    }
    m_header->setFixedHeight(28);
    layout->addWidget(m_header);
    m_header->installEventFilter(this);
    connect(m_settings, &QToolButton::clicked, this, &CanvasCard::editRequested);
    connect(m_remove, &QToolButton::clicked, this, &CanvasCard::removeRequested);

    switch (m_kind) {
    case Kind::Waveform:
        m_plot = new RealtimePlotWidget(this);
        m_plot->setObjectName(QStringLiteral("canvasWaveform"));
        m_plot->setMinimumHeight(100);
        m_plot->setCapacity(4000);
        m_plot->setVisibleSpan(300);
        m_plot->setMaximumVisiblePoints(900);
        m_plot->setPointsVisible(false);
        m_plot->setRefreshRate(0);
        layout->addWidget(m_plot, 1);
        break;
    case Kind::Value:
    case Kind::Level:
        m_value = new TitleLabel(QStringLiteral("—"), this);
        m_value->setObjectName(QStringLiteral("canvasValue"));
        m_value->setAlignment(Qt::AlignCenter);
        m_value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        layout->addWidget(m_value, 1);
        if (m_kind == Kind::Level) {
            m_level = new ProgressBar(this, false);
            m_level->setRange(0, 1000);
            m_level->setTextVisible(false);
            layout->addWidget(m_level);
        }
        break;
    case Kind::RawData:
        m_rawText = new PlainTextEdit(this);
        m_rawText->setObjectName(QStringLiteral("canvasRawData"));
        m_rawText->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        m_rawText->setReadOnly(true);
        layout->addWidget(m_rawText, 1);
        break;
    case Kind::Image:
        m_cameraView = new CanvasImageView(this);
        layout->addWidget(m_cameraView, 1);
        m_cameraResolution = new CaptionLabel(this);
        m_cameraResolution->setObjectName(QStringLiteral("canvasImageResolution"));
        AppUi::setMutedTextColor(m_cameraResolution);
        m_cameraResolution->hide();
        layout->addWidget(m_cameraResolution);
        break;
    case Kind::Attitude:
        m_attitudeView = new CanvasAttitudeView(this);
        layout->addWidget(m_attitudeView, 1);
        break;
    case Kind::Command:
    case Kind::Switch:
    case Kind::Parameter: {
        auto *row = new QHBoxLayout;
        if (m_kind == Kind::Switch) {
            m_parameterSwitch = new SwitchButton(this);
            m_parameterSwitch->setObjectName(QStringLiteral("canvasParameterSwitch"));
            m_parameterSwitch->setOnText(AppI18n::text("开"));
            m_parameterSwitch->setOffText(AppI18n::text("关"));
            m_parameterSwitch->indicator()->setAccessibleName(AppI18n::text("开关"));
            row->addWidget(m_parameterSwitch, 0, Qt::AlignCenter);
            connect(m_parameterSwitch, &SwitchButton::checkedChanged, this,
                    [this](bool checked) { sendParameter(checked ? m_switchOnValue : m_switchOffValue); });
        } else {
            m_send = new PrimaryPushButton(icon(FluentIcon::Send), AppI18n::text("发送"), this);
            m_send->setObjectName(QStringLiteral("canvasSend"));
            AppUi::installFluentToolTip(m_send);
            connect(m_send, &QPushButton::clicked, this, &CanvasCard::sendOutput);
            row->addWidget(m_send, 0, Qt::AlignCenter);
        }
        if (m_kind == Kind::Parameter) {
            m_low = -100;
            // The send click commits the spin box itself, preventing a second write on focus loss.
            m_send->setFocusPolicy(Qt::TabFocus);
            m_parameterInput = new DoubleSpinBox(this);
            m_parameterInput->setObjectName(QStringLiteral("canvasParameterInput"));
            m_parameterInput->setAccessibleName(AppI18n::text("待发送值"));
            m_parameterInput->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            m_parameterInput->setDecimals(6);
            m_parameterInput->setKeyboardTracking(false);
            row->insertWidget(0, m_parameterInput, 1);
        }
        layout->addLayout(row);
        if (m_parameterInput) {
            m_autoSend = new SwitchButton(this);
            m_autoSend->setObjectName(QStringLiteral("canvasParameterAutoSend"));
            m_autoSend->setOnText(AppI18n::text("自动发送"));
            m_autoSend->setOffText(m_autoSend->onText());
            m_autoSend->indicator()->setAccessibleName(m_autoSend->onText());
            layout->addWidget(m_autoSend, 0, Qt::AlignLeft);
            connect(m_parameterInput, &QDoubleSpinBox::valueChanged, this, [this](double value) {
                if (isVisible() && m_autoSend->isChecked())
                    sendParameter(value);
            });
        }
        m_outputStatus = new CaptionLabel(this);
        m_outputStatus->setObjectName(QStringLiteral("canvasOutputStatus"));
        m_outputStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_outputStatus->setWordWrap(true);
        AppUi::setMutedTextColor(m_outputStatus);
        layout->addWidget(m_outputStatus);
        layout->addStretch(1);
        break;
    }
    }

    m_grip = new CaptionLabel(QStringLiteral("◢"), this);
    m_grip->setObjectName(QStringLiteral("canvasCardGrip"));
    m_grip->setCursor(Qt::SizeFDiagCursor);
    m_grip->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_grip->setFixedSize(18, 14);
    AppUi::setMutedTextColor(m_grip);
    m_grip->installEventFilter(this);
    layout->addWidget(m_grip, 0, Qt::AlignRight);

    const bool large = kind == Kind::Waveform || kind == Kind::RawData || kind == Kind::Image || kind == Kind::Attitude;
    setMinimumSize(large ? QSize(248, 176) : m_parameterInput ? QSize(236, 152) : QSize(168, 112));
    resize(large ? QSize(400, 240) : m_parameterInput ? QSize(288, 160) : QSize(200, 128));
    applyConfig(true);
    setEditing(false);
}

void CanvasCard::setEditing(bool editing)
{
    m_editing = editing;
    m_settings->setVisible(editing || takesParameterTemplate(m_kind));
    m_remove->setVisible(editing);
    m_grip->setVisible(editing);
    m_header->setCursor(editing ? Qt::SizeAllCursor : Qt::ArrowCursor);
    if (m_parameterInput)
        m_parameterInput->setEnabled(!editing);
    updateOutputState();
}

void CanvasCard::setParameterContext(bool seekFreeActive, bool connected)
{
    m_seekFreeActive = seekFreeActive;
    m_connected = connected;
    if (!m_connected || (usesSeekFreeOutput() && !m_seekFreeActive)) {
        for (auto *control : {m_autoSend, m_parameterSwitch}) {
            if (control && control->isChecked()) {
                const QSignalBlocker blocker(control);
                control->setChecked(false);
            }
        }
    }
    updateOutputState();
}

bool CanvasCard::usesSeekFreeOutput() const { return m_mode == QLatin1String(ParameterMode); }

bool CanvasCard::hasParameterTemplate() const
{
    return m_mode == QLatin1String(TextTemplateMode) || m_mode == QLatin1String(HexTemplateMode);
}

bool CanvasCard::canSendParameter() const
{
    return !m_editing && m_connected && (usesSeekFreeOutput() ? m_seekFreeActive : m_templateValid);
}

void CanvasCard::sendParameter(double value)
{
    if (m_configuring || !canSendParameter())
        return;
    if (usesSeekFreeOutput()) {
        emit parameterRequested(m_parameterChannel, value);
    } else if (m_mode == QLatin1String(TextTemplateMode)) {
        emit parameterPayloadRequested(renderTextTemplate(m_textTemplate, value), QStringLiteral("text"), m_ending);
    } else {
        emit parameterPayloadRequested(renderHexTemplate(m_hexTemplate, value), QStringLiteral("hex"),
                                       QStringLiteral("none"));
    }
}

void CanvasCard::updateOutputState()
{
    if (!m_outputStatus)
        return;
    if (usesSeekFreeOutput() || hasParameterTemplate()) {
        QString status;
        if (usesSeekFreeOutput() && !m_seekFreeActive)
            status = takesParameterTemplate(m_kind) ? AppI18n::text("当前使用逐飞参数。点齿轮可切换发送格式。")
                                                    : AppI18n::text("调参需要选择 SeekFree V1 或 V2 协议");
        else if (hasParameterTemplate() && !m_templateValid)
            status = AppI18n::text("点齿轮填写调参模板");
        else if (!m_connected)
            status = AppI18n::text("请先连接串口或网络");
        m_outputStatus->setText(status);
        m_outputStatus->setVisible(!m_editing && !status.isEmpty());
        const bool allowed = canSendParameter();
        if (m_send) {
            m_send->setToolTip(status);
            m_send->setEnabled(allowed);
        }
        if (m_autoSend)
            m_autoSend->setEnabled(allowed);
        if (m_parameterSwitch)
            m_parameterSwitch->setEnabled(allowed);
        return;
    }
    m_outputStatus->hide();
    m_send->setToolTip(m_payload.isEmpty() ? AppI18n::text("在控件设置中填写发送内容") : m_payload.left(160));
    m_send->setEnabled(!m_editing && !m_payload.isEmpty());
}

void CanvasCard::sendOutput()
{
    if (!usesSeekFreeOutput() && !hasParameterTemplate()) {
        emit sendRequested(m_payload, m_mode, m_ending);
        return;
    }
    if (m_parameterInput) {
        const QSignalBlocker blocker(m_parameterInput);
        m_parameterInput->interpretText();
        sendParameter(m_parameterInput->value());
    } else {
        sendParameter(m_parameterValue);
    }
}

void CanvasCard::setRendering(bool rendering)
{
    if (m_plot) {
        m_plot->setUpdatesEnabled(rendering);
        m_plot->setRefreshRate(rendering ? PlotFrameRate : 0);
    }
}

void CanvasCard::setCameraFrame(const QImage &frame, const QString &waitingText)
{
    if (!m_cameraView)
        return;
    m_cameraView->setFrame(frame, waitingText);
    m_cameraResolution->setVisible(!frame.isNull());
    if (!frame.isNull())
        m_cameraResolution->setText(QStringLiteral("%1 × %2").arg(frame.width()).arg(frame.height()));
}

void CanvasCard::appendSample(qint64 index, const AppPlot::PlotSample &sample)
{
    if (m_attitudeView) {
        const bool quaternion = m_attitudeMode == QLatin1String("quaternion");
        std::array<double, 4> values{};
        for (int axis = 0; axis < (quaternion ? 4 : 3); ++axis) {
            const auto it = std::find_if(sample.cbegin(), sample.cend(),
                                         [&](const auto &point) { return point.name == m_attitudeChannels.at(axis); });
            if (it == sample.cend() || !std::isfinite(it->value))
                return;
            values[axis] = it->value;
        }
        if (quaternion) {
            const double norm = std::hypot(std::hypot(values[0], values[1]), std::hypot(values[2], values[3]));
            if (std::isfinite(norm) && norm > 0)
                m_attitude = QQuaternion(float(values[3] / norm), float(values[0] / norm), float(values[1] / norm),
                                         float(values[2] / norm));
        } else {
            constexpr double DegreesPerRadian = 57.29577951308232;
            const double factor = m_attitudeMode == QLatin1String("radians") ? DegreesPerRadian : 1.0;
            const auto degrees = [&](int axis) { return float(std::remainder(values[axis], 360.0 / factor) * factor); };
            m_attitude = QQuaternion::fromAxisAndAngle(0, 0, 1, degrees(2)) *
                         QQuaternion::fromAxisAndAngle(0, 1, 0, degrees(1)) *
                         QQuaternion::fromAxisAndAngle(1, 0, 0, degrees(0));
        }
    }
    if (!m_plot)
        return;
    for (const auto &value : sample) {
        const qsizetype series = m_channels.indexOf(value.name);
        if (series < 0)
            continue;
        double number = value.value;
        if (m_averageWindow > 1) {
            auto &average = m_averages[value.name];
            average.values.enqueue(number);
            average.sum += number;
            if (average.values.size() > m_averageWindow)
                average.sum -= average.values.dequeue();
            number = average.sum / double(average.values.size());
        }
        m_plot->appendPoint(int(series), qreal(index), number);
    }
}

void CanvasCard::refresh(const QHash<QString, double> &values, const QByteArray &bytes)
{
    if (m_attitudeView)
        m_attitudeView->setAttitude(m_attitude);
    if (m_value) {
        const auto reading = values.constFind(m_channels.first());
        const bool found = reading != values.cend();
        m_value->setText(found ? QString::number(reading.value(), 'g', 9) : QStringLiteral("—"));
        if (m_level) {
            const double level = found ? (qBound(m_low, reading.value(), m_high) - m_low) / (m_high - m_low) : 0.0;
            m_level->setValue(qRound(1000 * level));
        }
    }
    if (m_rawText && m_renderedBytes != bytes) {
        m_renderedBytes = bytes;
        QString text = m_mode == QLatin1String("hex") ? bytesToHex(bytes)
                                                      : AppTextEncoding::toTerminalText(QString::fromUtf8(bytes));
        m_rawText->setPlainText(text);
        m_rawText->moveCursor(QTextCursor::End);
    }
}

void CanvasCard::clearSamples()
{
    resetInputState();
    if (m_plot) {
        m_plot->clear();
        m_plot->resetView();
    }
}

void CanvasCard::resetInputState()
{
    m_averages.clear();
    m_attitude.reset();
}

bool CanvasCard::readsData() const { return usesChannels(m_kind) || m_rawText || m_cameraView || m_attitudeView; }

void CanvasCard::setRouteDescription(const QString &description)
{
    m_routeDescription = description;
    m_header->setToolTip(QStringLiteral("%1\n%2").arg(m_caption->text(), description));
}

void CanvasCard::applyConfig(bool channelsChanged)
{
    const QString title = m_title.isEmpty() ? kindTitle(m_kind) : m_title;
    QString detail;
    if (usesChannels(m_kind))
        detail = m_channels.join(QStringLiteral(", "));
    else if (usesSeekFreeOutput())
        detail = AppI18n::text("参数 %1").arg(m_parameterChannel);
    else if (hasParameterTemplate())
        detail = AppI18n::text(m_mode == QLatin1String(TextTemplateMode) ? "文本模板" : "HEX 模板");
    m_caption->setText(detail.isEmpty() ? title : QStringLiteral("%1 · %2").arg(title, detail));
    m_caption->setToolTip(m_routeDescription.isEmpty()
                              ? m_caption->text()
                              : QStringLiteral("%1\n%2").arg(m_caption->text(), m_routeDescription));
    setAccessibleName(title);
    if (m_plot && channelsChanged) {
        m_plot->clearSeries();
        for (const QString &channel : m_channels)
            m_plot->addSeries(channel);
        m_plot->setLegendVisible(m_channels.size() > 1);
        m_plot->resetView();
    }
    if (m_rawText) {
        m_renderedBytes.clear();
        m_rawText->clear();
    }
    if (m_parameterInput) {
        const QSignalBlocker blocker(m_parameterInput);
        m_parameterInput->setRange(m_low, m_high);
        m_parameterInput->setSingleStep(m_parameterStep);
    }
    m_templateValid = hasParameterTemplate() && parameterTemplateError(m_mode, m_textTemplate, m_hexTemplate).isEmpty();
    setParameterContext(m_seekFreeActive, m_connected);
}

void CanvasCard::edit(const QStringList &availableChannels, int waveformChannelCount, int defaultChannelCount,
                      const QHash<QString, QString> &sources, const QList<QPair<QString, QString>> &protocols)
{
    const QScopedValueRollback configuring(m_configuring, true);
    QDialog dialog(window());
    dialog.setWindowTitle(AppI18n::text("配置控件"));
    dialog.resize(460, 220);
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *title = new LineEdit(&dialog);
    title->setText(m_title);
    title->setPlaceholderText(kindTitle(m_kind));
    title->setMaxLength(80);
    form->addRow(AppI18n::text("标题"), title);
    ComboBox *sourcePicker = nullptr;
    ComboBox *protocolPicker = nullptr;
    if (readsData()) {
        sourcePicker = new ComboBox(&dialog);
        sourcePicker->setObjectName(QStringLiteral("canvasSource"));
        sourcePicker->addItem(AppI18n::text("当前会话"), {}, QString());
        auto keys = sources.keys();
        keys.sort();
        for (const auto &key : keys)
            sourcePicker->addItem(sources.value(key), {}, key);
        if (!m_source.isEmpty() && !sources.contains(m_source))
            sourcePicker->addItem(AppI18n::text("会话不可用（%1）").arg(m_source), {}, m_source);
        sourcePicker->setCurrentIndex(qMax(0, sourcePicker->findData(m_source)));
        form->addRow(AppI18n::text("数据来源"), sourcePicker);
        protocolPicker = new ComboBox(&dialog);
        protocolPicker->setObjectName(QStringLiteral("canvasInputProtocol"));
        protocolPicker->addItem(AppI18n::text("跟随画布协议"), {}, QString());
        for (const auto &[key, label] : protocols)
            protocolPicker->addItem(label, {}, key);
        protocolPicker->setCurrentIndex(qMax(0, protocolPicker->findData(m_inputProtocol)));
        form->addRow(AppI18n::text("输入协议"), protocolPicker);
    }
    SpinBox *imageId = nullptr;
    if (m_cameraView) {
        imageId = new SpinBox(&dialog);
        imageId->setObjectName(QStringLiteral("canvasImageId"));
        imageId->setRange(0, std::numeric_limits<int>::max());
        imageId->setValue(m_imageId);
        form->addRow(AppI18n::text("VOFA+ 图像 ID"), imageId);
    }

    LineEdit *channels = nullptr;
    QList<CheckBox *> waveformChecks;
    DoubleSpinBox *low = nullptr;
    DoubleSpinBox *high = nullptr;
    DoubleSpinBox *step = nullptr;
    ComboBox *mode = nullptr;
    PlainTextEdit *payload = nullptr;
    PlainTextEdit *textTemplate = nullptr;
    PlainTextEdit *hexTemplate = nullptr;
    ComboBox *ending = nullptr;
    SpinBox *parameterChannel = nullptr;
    DoubleSpinBox *parameterValue = nullptr;
    DoubleSpinBox *switchOn = nullptr;
    DoubleSpinBox *switchOff = nullptr;
    SpinBox *averageWindow = nullptr;
    ComboBox *attitudeMode = nullptr;
    std::array<ComboBox *, 4> attitudeAxes{};
    if (m_plot) {
        auto *picker = new QWidget(&dialog);
        picker->setObjectName(QStringLiteral("canvasWaveformChannels"));
        waveformChecks = waveformChannelChecks(picker, waveformChannelCount, m_channels);
        form->addRow(AppI18n::text("通道"), picker);
        connect(protocolPicker, &ComboBox::currentIndexChanged, &dialog,
                [&, picker, channelCount = waveformChannelCount]() mutable {
                    const QString key = protocolPicker->currentData().toString();
                    const int count =
                        key.isEmpty()                        ? defaultChannelCount
                        : key == QLatin1String("seekFreeV1") ? SeekFree::waveformChannelCount(SeekFree::Protocol::V1)
                        : key == QLatin1String("seekFreeV2") ? SeekFree::waveformChannelCount(SeekFree::Protocol::V2)
                                                             : AppPlot::MaximumChannels;
                    if (count == channelCount)
                        return;
                    QStringList checked;
                    for (auto *check : std::as_const(waveformChecks)) {
                        if (check->isChecked())
                            checked.append(check->text());
                        delete check;
                    }
                    delete picker->layout();
                    waveformChecks = waveformChannelChecks(picker, count, checked);
                    channelCount = count;
                });
        averageWindow = new SpinBox(&dialog);
        averageWindow->setObjectName(QStringLiteral("canvasAverageWindow"));
        averageWindow->setRange(1, 128);
        averageWindow->setValue(m_averageWindow);
        form->addRow(AppI18n::text("移动平均点数"), averageWindow);
    } else if (m_attitudeView) {
        attitudeMode = new ComboBox(&dialog);
        attitudeMode->setObjectName(QStringLiteral("canvasAttitudeMode"));
        attitudeMode->addItem(AppI18n::text("欧拉角（度）"), {}, QStringLiteral("degrees"));
        attitudeMode->addItem(AppI18n::text("欧拉角（弧度）"), {}, QStringLiteral("radians"));
        attitudeMode->addItem(AppI18n::text("四元数（X、Y、Z、W）"), {}, QStringLiteral("quaternion"));
        attitudeMode->setCurrentIndex(qMax(0, attitudeMode->findData(m_attitudeMode)));
        form->addRow(AppI18n::text("姿态输入"), attitudeMode);
        const QString labels = QStringLiteral("XYZW");
        for (int axis = 0; axis < int(attitudeAxes.size()); ++axis) {
            auto *picker = new ComboBox(&dialog);
            attitudeAxes[axis] = picker;
            picker->setObjectName(QStringLiteral("canvasAttitude%1").arg(labels.at(axis)));
            for (int channel = 1; channel <= AppPlot::MaximumChannels; ++channel) {
                const auto name = QStringLiteral("CH%1").arg(channel);
                picker->addItem(name, {}, name);
            }
            picker->setCurrentIndex(qMax(0, picker->findData(m_attitudeChannels.at(axis))));
            form->addRow(QString(labels.at(axis)), picker);
        }
        const auto updateAttitudeMode = [form, attitudeMode, scalar = attitudeAxes[3]]() {
            form->setRowVisible(scalar, attitudeMode->currentData().toString() == QLatin1String("quaternion"));
        };
        connect(attitudeMode, &ComboBox::currentIndexChanged, &dialog, updateAttitudeMode);
        updateAttitudeMode();
    } else if (usesChannels(m_kind)) {
        channels = new LineEdit(&dialog);
        channels->setObjectName(QStringLiteral("canvasChannelEdit"));
        channels->setText(m_channels.join(QStringLiteral(", ")));
        channels->setPlaceholderText(QStringLiteral("CH1"));
        channels->setMaxLength(192);
        form->addRow(AppI18n::text("通道"), channels);
    }
    if (usesChannels(m_kind) && !availableChannels.isEmpty()) {
        auto *detected = new CaptionLabel(availableChannels.join(QStringLiteral(", ")), &dialog);
        detected->setWordWrap(true);
        detected->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(AppI18n::text("已收到的通道"), detected);
    }
    if (m_level || m_parameterInput) {
        low = new DoubleSpinBox(&dialog);
        high = new DoubleSpinBox(&dialog);
        const double limit = m_parameterInput ? ParameterLimit : LevelLimit;
        for (auto *spin : {low, high}) {
            spin->setDecimals(6);
            spin->setRange(-limit, limit);
        }
        low->setValue(m_low);
        high->setValue(m_high);
        form->addRow(AppI18n::text("最小值"), low);
        form->addRow(AppI18n::text("最大值"), high);
    }
    if (m_parameterInput) {
        step = new DoubleSpinBox(&dialog);
        step->setObjectName(QStringLiteral("canvasParameterStep"));
        step->setDecimals(6);
        step->setRange(SmallestStep, ParameterLimit);
        step->setValue(m_parameterStep);
        form->addRow(AppI18n::text("步进"), step);
    }
    if (m_rawText || m_kind == Kind::Command) {
        mode = new ComboBox(&dialog);
        mode->setObjectName(QStringLiteral("canvasOutputMode"));
        mode->addItem(m_rawText ? QStringLiteral("UTF-8") : AppI18n::text("文本"), {}, QStringLiteral("text"));
        mode->addItem(QStringLiteral("HEX"), {}, QStringLiteral("hex"));
        if (m_kind == Kind::Command)
            mode->addItem(AppI18n::text("逐飞参数"), {}, QString::fromLatin1(ParameterMode));
        mode->setCurrentIndex(mode->findData(m_mode));
        form->addRow(AppI18n::text("格式"), mode);
    } else if (takesParameterTemplate(m_kind)) {
        mode = new ComboBox(&dialog);
        mode->setObjectName(QStringLiteral("canvasOutputMode"));
        mode->addItem(AppI18n::text("逐飞参数"), {}, QString::fromLatin1(ParameterMode));
        mode->addItem(AppI18n::text("文本模板"), {}, QString::fromLatin1(TextTemplateMode));
        mode->addItem(AppI18n::text("HEX 模板"), {}, QString::fromLatin1(HexTemplateMode));
        mode->setCurrentIndex(mode->findData(m_mode));
        form->addRow(AppI18n::text("发送格式"), mode);
    }
    if (m_send || m_parameterSwitch) {
        parameterChannel = new SpinBox(&dialog);
        parameterChannel->setObjectName(QStringLiteral("canvasParameterChannel"));
        parameterChannel->setRange(1, SeekFree::ParameterCount);
        parameterChannel->setValue(m_parameterChannel);
        form->addRow(AppI18n::text("参数通道"), parameterChannel);
    }
    if (m_kind == Kind::Command) {
        parameterValue = new DoubleSpinBox(&dialog);
        parameterValue->setObjectName(QStringLiteral("canvasParameterValue"));
        parameterValue->setDecimals(6);
        parameterValue->setRange(-ParameterLimit, ParameterLimit);
        parameterValue->setValue(m_parameterValue);
        form->addRow(AppI18n::text("发送数值"), parameterValue);
        payload = new PlainTextEdit(&dialog);
        payload->setObjectName(QStringLiteral("canvasPayloadEdit"));
        payload->setFixedHeight(100);
        payload->setPlainText(m_payload);
        form->addRow(AppI18n::text("发送内容"), payload);
        ending = lineEndingEditor(m_ending, &dialog);
        form->addRow(AppI18n::text("行尾"), ending);
        const auto updateFormat = [=]() {
            const bool parameter = mode->currentData().toString() == QLatin1String(ParameterMode);
            form->setRowVisible(parameterChannel, parameter);
            form->setRowVisible(parameterValue, parameter);
            form->setRowVisible(payload, !parameter);
            form->setRowVisible(ending, !parameter);
        };
        connect(mode, &ComboBox::currentIndexChanged, &dialog, updateFormat);
        updateFormat();
    }
    if (takesParameterTemplate(m_kind)) {
        textTemplate = new PlainTextEdit(&dialog);
        textTemplate->setObjectName(QStringLiteral("canvasParameterTextTemplate"));
        textTemplate->setPlaceholderText(QStringLiteral("kp:%.2f"));
        textTemplate->setPlainText(m_textTemplate);
        textTemplate->setFixedHeight(64);
        form->addRow(AppI18n::text("命令模板"), textTemplate);
        hexTemplate = new PlainTextEdit(&dialog);
        hexTemplate->setObjectName(QStringLiteral("canvasParameterHexTemplate"));
        hexTemplate->setPlaceholderText(QStringLiteral("AA 01 %% 55"));
        hexTemplate->setPlainText(m_hexTemplate);
        hexTemplate->setFixedHeight(64);
        form->addRow(AppI18n::text("命令模板"), hexTemplate);
        ending = lineEndingEditor(m_ending, &dialog);
        form->addRow(AppI18n::text("行尾"), ending);
        auto *hint = new CaptionLabel(&dialog);
        hint->setWordWrap(true);
        AppUi::setMutedTextColor(hint);
        form->addRow(hint);
        const auto updateMode = [=]() {
            const QString selected = mode->currentData().toString();
            const bool text = selected == QLatin1String(TextTemplateMode);
            const bool hex = selected == QLatin1String(HexTemplateMode);
            form->setRowVisible(parameterChannel, !text && !hex);
            form->setRowVisible(textTemplate, text);
            form->setRowVisible(ending, text);
            form->setRowVisible(hexTemplate, hex);
            form->setRowVisible(hint, text || hex);
            hint->setText(text ? AppI18n::text("用 %f、%.2f 或 %d 填入数值，行尾可选 LF 或 CRLF。")
                               : AppI18n::text("%% 会替换成 4 字节的小端 Float32 数值。"));
        };
        connect(mode, &ComboBox::currentIndexChanged, &dialog, updateMode);
        updateMode();
    }
    if (m_parameterSwitch) {
        switchOn = new DoubleSpinBox(&dialog);
        switchOff = new DoubleSpinBox(&dialog);
        for (auto *value : {switchOn, switchOff}) {
            value->setDecimals(6);
            value->setRange(-ParameterLimit, ParameterLimit);
        }
        switchOn->setObjectName(QStringLiteral("canvasSwitchOnValue"));
        switchOn->setValue(m_switchOnValue);
        switchOff->setObjectName(QStringLiteral("canvasSwitchOffValue"));
        switchOff->setValue(m_switchOffValue);
        form->addRow(AppI18n::text("开启值"), switchOn);
        form->addRow(AppI18n::text("关闭值"), switchOff);
    }
    auto *error = new CaptionLabel(&dialog);
    error->setWordWrap(true);
    error->hide();
    layout->addWidget(error);
    auto *buttons = new QHBoxLayout;
    auto *cancel = new PushButton(AppI18n::text("取消"), &dialog);
    auto *save = new PrimaryPushButton(AppI18n::text("保存"), &dialog);
    save->setObjectName(QStringLiteral("canvasCardSave"));
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(save);
    layout->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        QString message;
        if (low && low->value() >= high->value())
            message = AppI18n::text("最大值必须大于最小值。");
        if (payload && mode->currentData().toString() == QLatin1String("hex") && !payload->toPlainText().isEmpty() &&
            !parseHexPayload(payload->toPlainText()).ok)
            message = AppI18n::text("HEX 输入无效");
        if (message.isEmpty() && textTemplate)
            message = parameterTemplateError(mode->currentData().toString(), textTemplate->toPlainText(),
                                             hexTemplate->toPlainText());
        if (!message.isEmpty()) {
            error->setText(message);
            error->show();
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted)
        return;

    const QStringList previous = m_channels;
    m_title = title->text().trimmed();
    if (sourcePicker) {
        m_source = sourcePicker->currentData().toString();
        m_inputProtocol = protocolPicker->currentData().toString();
    }
    if (averageWindow && m_averageWindow != averageWindow->value()) {
        m_averageWindow = averageWindow->value();
        clearSamples();
    }
    if (attitudeMode) {
        const auto format = attitudeMode->currentData().toString();
        QStringList axes;
        for (const auto *picker : attitudeAxes)
            axes.append(picker->currentData().toString());
        if (m_attitudeMode != format || m_attitudeChannels != axes)
            m_attitude.reset();
        m_attitudeMode = format;
        m_attitudeChannels = axes;
    }
    if (imageId)
        m_imageId = imageId->value();
    if (m_plot) {
        QStringList selected;
        for (auto *check : waveformChecks) {
            if (check->isChecked())
                selected.append(check->text());
        }
        // Keep previously selected series in the same order when the dialog is saved.
        m_channels.removeIf([&selected](const QString &name) { return !selected.contains(name); });
        m_channels.append(selected);
        m_channels = channelList(m_channels, AppPlot::MaximumChannels);
    } else if (channels) {
        m_channels = channelList(channels->text().split(u','), 1);
        if (m_channels.isEmpty())
            m_channels.append(QStringLiteral("CH1"));
    }
    if (low) {
        m_low = low->value();
        m_high = high->value();
    }
    if (step)
        m_parameterStep = step->value();
    if (parameterChannel)
        m_parameterChannel = parameterChannel->value();
    if (parameterValue)
        m_parameterValue = parameterValue->value();
    if (switchOn) {
        m_switchOnValue = switchOn->value();
        m_switchOffValue = switchOff->value();
    }
    if (mode) {
        const QString format = mode->currentData().toString();
        if (m_autoSend && m_mode != format)
            m_autoSend->setChecked(false);
        m_mode = format;
    }
    if (payload)
        m_payload = payload->toPlainText();
    if (ending)
        m_ending = ending->currentData().toString();
    if (textTemplate) {
        m_textTemplate = textTemplate->toPlainText();
        m_hexTemplate = hexTemplate->toPlainText();
    }
    if (previous != m_channels)
        m_averages.clear();
    applyConfig(previous != m_channels);
    emit layoutChanged();
}

QJsonObject CanvasCard::toJson() const
{
    QString key;
    for (const auto &[kind, name] : KindKeys) {
        if (kind == m_kind)
            key = QString::fromLatin1(name);
    }
    return {{QStringLiteral("type"), key},
            {QStringLiteral("title"), m_title},
            {QStringLiteral("x"), x()},
            {QStringLiteral("y"), y()},
            {QStringLiteral("width"), width()},
            {QStringLiteral("height"), height()},
            {QStringLiteral("channels"), QJsonArray::fromStringList(m_channels)},
            {QStringLiteral("min"), m_low},
            {QStringLiteral("max"), m_high},
            {QStringLiteral("mode"), m_mode},
            {QStringLiteral("payload"), m_payload},
            {QStringLiteral("lineEnding"), m_ending},
            {QStringLiteral("textTemplate"), m_textTemplate},
            {QStringLiteral("hexTemplate"), m_hexTemplate},
            {QStringLiteral("parameterChannel"), m_parameterChannel},
            {QStringLiteral("parameterValue"), m_parameterValue},
            {QStringLiteral("parameterStep"), m_parameterStep},
            {QStringLiteral("switchOnValue"), m_switchOnValue},
            {QStringLiteral("switchOffValue"), m_switchOffValue},
            {QStringLiteral("imageId"), m_imageId},
            {QStringLiteral("source"), m_source},
            {QStringLiteral("inputProtocol"), m_inputProtocol},
            {QStringLiteral("averageWindow"), m_averageWindow},
            {QStringLiteral("attitudeMode"), m_attitudeMode},
            {QStringLiteral("attitudeChannels"), QJsonArray::fromStringList(m_attitudeChannels)}};
}

void CanvasCard::restore(const QJsonObject &state)
{
    m_title = state.value(QStringLiteral("title")).toString().left(80);
    m_imageId = qMax(0, state.value(QStringLiteral("imageId")).toInt());
    m_source = state.value(QStringLiteral("source")).toString();
    m_inputProtocol = state.value(QStringLiteral("inputProtocol")).toString();
    m_averageWindow = qBound(1, state.value(QStringLiteral("averageWindow")).toInt(1), 128);
    const auto attitudeMode = state.value(QStringLiteral("attitudeMode")).toString();
    if (attitudeMode == QLatin1String("radians") || attitudeMode == QLatin1String("quaternion"))
        m_attitudeMode = attitudeMode;
    const auto axes = state.value(QStringLiteral("attitudeChannels")).toArray();
    for (qsizetype i = 0; i < qMin(axes.size(), m_attitudeChannels.size()); ++i) {
        const auto axis = axes.at(i).toString();
        bool ok = false;
        const int number = axis.startsWith(QLatin1String("CH")) ? QStringView(axis).sliced(2).toInt(&ok) : 0;
        if (ok && number > 0 && number <= AppPlot::MaximumChannels)
            m_attitudeChannels[i] = QStringLiteral("CH%1").arg(number);
    }
    QStringList channels;
    const QJsonValue savedChannels = state.value(QStringLiteral("channels"));
    for (const auto &channel : savedChannels.toArray())
        channels.append(channel.toString());
    channels = channelList(channels, m_plot ? AppPlot::MaximumChannels : 1);
    if (!channels.isEmpty() || (m_plot && savedChannels.isArray() && savedChannels.toArray().isEmpty()))
        m_channels = channels;
    const double limit = m_parameterInput ? ParameterLimit : LevelLimit;
    const double low = qBound(-limit, state.value(QStringLiteral("min")).toDouble(m_low), limit);
    const double high = qBound(-limit, state.value(QStringLiteral("max")).toDouble(m_high), limit);
    if (low < high) {
        m_low = low;
        m_high = high;
    }
    const QString mode = state.value(QStringLiteral("mode")).toString();
    if (takesParameterTemplate(m_kind)) {
        m_mode = mode == QLatin1String(TextTemplateMode) || mode == QLatin1String(HexTemplateMode)
                     ? mode
                     : QString::fromLatin1(ParameterMode);
    } else if (mode == QLatin1String("hex") || (m_kind == Kind::Command && mode == QLatin1String(ParameterMode))) {
        m_mode = mode;
    } else {
        m_mode = QStringLiteral("text");
    }
    m_payload = state.value(QStringLiteral("payload")).toString();
    m_ending = state.value(QStringLiteral("lineEnding")).toString(QStringLiteral("none"));
    m_textTemplate = state.value(QStringLiteral("textTemplate")).toString();
    m_hexTemplate = state.value(QStringLiteral("hexTemplate")).toString();
    m_parameterChannel = qBound(1, state.value(QStringLiteral("parameterChannel")).toInt(1), SeekFree::ParameterCount);
    m_parameterValue =
        qBound(-ParameterLimit, state.value(QStringLiteral("parameterValue")).toDouble(), ParameterLimit);
    m_parameterStep = qBound(SmallestStep, state.value(QStringLiteral("parameterStep")).toDouble(1.0), ParameterLimit);
    m_switchOnValue =
        qBound(-ParameterLimit, state.value(QStringLiteral("switchOnValue")).toDouble(1.0), ParameterLimit);
    m_switchOffValue =
        qBound(-ParameterLimit, state.value(QStringLiteral("switchOffValue")).toDouble(0.0), ParameterLimit);
    move(qBound(0, state.value(QStringLiteral("x")).toInt(), CanvasLimit),
         qBound(0, state.value(QStringLiteral("y")).toInt(), CanvasLimit));
    resize(qBound(minimumWidth(), state.value(QStringLiteral("width")).toInt(width()), CardSizeLimit),
           qBound(minimumHeight(), state.value(QStringLiteral("height")).toInt(height()), CardSizeLimit));
    applyConfig(true);
}

bool CanvasCard::eventFilter(QObject *watched, QEvent *event)
{
    if (m_editing && (watched == m_header || watched == m_grip)) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                m_dragHandle = watched;
                m_dragStart = mouse->globalPosition().toPoint();
                m_dragGeometry = geometry();
                raise();
                return true;
            }
        } else if (m_dragHandle == watched && event->type() == QEvent::MouseMove) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->buttons().testFlag(Qt::LeftButton)) {
                const QPoint delta = mouse->globalPosition().toPoint() - m_dragStart;
                if (watched == m_grip) {
                    resize(qBound(minimumWidth(), snap(m_dragGeometry.width() + delta.x()), CardSizeLimit),
                           qBound(minimumHeight(), snap(m_dragGeometry.height() + delta.y()), CardSizeLimit));
                } else {
                    move(qBound(0, snap(m_dragGeometry.x() + delta.x()), CanvasLimit),
                         qBound(0, snap(m_dragGeometry.y() + delta.y()), CanvasLimit));
                }
            }
            return true;
        } else if (m_dragHandle == watched && event->type() == QEvent::MouseButtonRelease) {
            m_dragHandle = nullptr;
            if (m_dragGeometry != geometry())
                emit layoutChanged();
            return true;
        }
    }
    return SimpleCardWidget::eventFilter(watched, event);
}
