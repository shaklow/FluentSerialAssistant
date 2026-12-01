#pragma once

#include "app/core/plot_value_parser.h"

#include <FluentQtWidgets/Widgets/CardWidget.h>

#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QPoint>
#include <QtCore/QQueue>
#include <QtGui/QQuaternion>
#include <optional>

class QLabel;
class QPushButton;
class QPlainTextEdit;
class QToolButton;
class QDoubleSpinBox;
class QImage;
class CanvasImageView;
class CanvasAttitudeView;

namespace FluentQt {
class CaptionLabel;
class ProgressBar;
class RealtimePlotWidget;
class SwitchButton;
} // namespace FluentQt

class CanvasCard : public FluentQt::SimpleCardWidget
{
    Q_OBJECT

  public:
    enum class Kind
    {
        Waveform,
        Value,
        Level,
        RawData,
        Command,
        Parameter,
        Switch,
        Image,
        Attitude
    };

    CanvasCard(Kind kind, QWidget *parent, bool seekFreeActive);
    static QString kindTitle(Kind kind);
    static std::optional<Kind> kindFromKey(const QString &key);
    void setEditing(bool editing);
    void setParameterContext(bool seekFreeActive, bool connected);
    void setRendering(bool rendering);
    bool displaysCamera() const { return m_cameraView != nullptr; }
    bool readsData() const;
    int imageId() const { return m_imageId; }
    QString source() const { return m_source; }
    QString inputProtocol() const { return m_inputProtocol; }
    int averageWindow() const { return m_averageWindow; }
    void setRouteDescription(const QString &description);
    void setCameraFrame(const QImage &frame, const QString &waitingText);
    void appendSample(qint64 index, const AppPlot::PlotSample &sample);
    void refresh(const QHash<QString, double> &values, const QByteArray &bytes);
    void clearSamples();
    void resetInputState();
    void edit(const QStringList &availableChannels, int waveformChannelCount, int defaultChannelCount,
              const QHash<QString, QString> &sources, const QList<QPair<QString, QString>> &protocols);
    QJsonObject toJson() const;
    void restore(const QJsonObject &state);

  signals:
    void editRequested();
    void removeRequested();
    void layoutChanged();
    void sendRequested(const QString &payload, const QString &mode, const QString &ending);
    void parameterPayloadRequested(const QString &payload, const QString &mode, const QString &ending);
    void parameterRequested(int channel, double value);

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    void applyConfig(bool channelsChanged);
    bool usesSeekFreeOutput() const;
    bool hasParameterTemplate() const;
    bool canSendParameter() const;
    void sendParameter(double value);
    void updateOutputState();
    void sendOutput();

    Kind m_kind;
    QString m_title;
    QStringList m_channels{QStringLiteral("CH1")};
    double m_low = 0.0;
    double m_high = 100.0;
    QString m_mode = QStringLiteral("text");
    QString m_payload;
    QString m_ending = QStringLiteral("none");
    QString m_textTemplate;
    QString m_hexTemplate;
    int m_parameterChannel = 1;
    double m_parameterValue = 0.0;
    double m_parameterStep = 1.0;
    double m_switchOnValue = 1.0;
    double m_switchOffValue = 0.0;
    int m_imageId = 0;
    QString m_source;
    QString m_inputProtocol;
    QString m_routeDescription;
    QString m_attitudeMode = QStringLiteral("degrees");
    QStringList m_attitudeChannels{QStringLiteral("CH1"), QStringLiteral("CH2"), QStringLiteral("CH3"),
                                   QStringLiteral("CH4")};
    std::optional<QQuaternion> m_attitude;
    struct Average
    {
        QQueue<double> values;
        double sum = 0;
    };
    QHash<QString, Average> m_averages;
    int m_averageWindow = 1;
    QWidget *m_header = nullptr;
    QLabel *m_caption = nullptr;
    QToolButton *m_settings = nullptr;
    QToolButton *m_remove = nullptr;
    FluentQt::CaptionLabel *m_grip = nullptr;
    QLabel *m_value = nullptr;
    FluentQt::RealtimePlotWidget *m_plot = nullptr;
    FluentQt::ProgressBar *m_level = nullptr;
    QPlainTextEdit *m_rawText = nullptr;
    QPushButton *m_send = nullptr;
    QDoubleSpinBox *m_parameterInput = nullptr;
    FluentQt::SwitchButton *m_autoSend = nullptr;
    FluentQt::SwitchButton *m_parameterSwitch = nullptr;
    FluentQt::CaptionLabel *m_outputStatus = nullptr;
    CanvasImageView *m_cameraView = nullptr;
    CanvasAttitudeView *m_attitudeView = nullptr;
    FluentQt::CaptionLabel *m_cameraResolution = nullptr;
    QObject *m_dragHandle = nullptr;
    QPoint m_dragStart;
    QRect m_dragGeometry;
    QByteArray m_renderedBytes;
    bool m_editing = false;
    bool m_configuring = false;
    bool m_seekFreeActive = false;
    bool m_connected = false;
    bool m_templateValid = false;
};
