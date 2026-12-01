#pragma once

#include "app/core/seekfree_protocol.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <array>
#include <functional>

class QAbstractButton;
class QDoubleSpinBox;
namespace FluentQt {
class ComboBox;
class CheckBox;
class Slider;
class TableWidget;
class TabWidget;
class CaptionLabel;
} // namespace FluentQt

class SeekFreeImageView;
class SeekFreePlot;

class SeekFreeWindow : public QWidget
{
    Q_OBJECT
  public:
    explicit SeekFreeWindow(QWidget *parent = nullptr);
    ~SeekFreeWindow() override;
    void feed(const QByteArray &bytes);
    void resetStream();
    void setConnection(bool connected, const QString &name);
    void setProtocol(SeekFree::Protocol protocol);
    SeekFree::Protocol protocol() const { return m_decoder.protocol(); }
    QImage currentImage() const;
    bool saveWave(const QString &path, QString *error = nullptr) const;
    bool loadWave(const QString &path, QString *error = nullptr);
    bool startRecording(const QString &path, QString *error = nullptr);
    void stopRecording();
    bool loadRecording(const QString &path, QString *error = nullptr);
    bool seekVideoFrame(int frame, QString *error = nullptr);
    int videoFrameCount() const { return m_videoOffsets.size(); }
    bool openPicture(const QString &path, QString *error = nullptr);
    void reportError(const QString &message);
    void setEmbedded(bool embedded);

  signals:
    void sendRequested(const QByteArray &bytes, const QString &source);
    void floatingRequested();

  protected:
    void closeEvent(QCloseEvent *event) override;

  private:
    QWidget *createWavePage();
    QWidget *createImagePage();
    QWidget *createParameterPage();
    QWidget *createGamepadPage();
    void appendWave(const QVector<double> &values);
    void applyPacket(const SeekFree::Packet &packet);
    void refreshImage();
    QImage liveImage() const;
    void recordCurrentFrame();
    void updateVideoInterval();
    void saveToolSettings();
    void sendParameter(int channel);
    void chooseFile(const QString &title, const QString &filter, bool save,
                    const std::function<bool(const QString &, QString *)> &operation);

    SeekFree::Decoder m_decoder;
    FluentQt::ComboBox *m_protocolCombo = nullptr;
    FluentQt::CaptionLabel *m_connectionLabel = nullptr;
    FluentQt::CaptionLabel *m_status = nullptr;
    FluentQt::TabWidget *m_tabs = nullptr;
    SeekFreePlot *m_wavePlot = nullptr;
    SeekFreePlot *m_ccdPlot = nullptr;
    FluentQt::TableWidget *m_channels = nullptr;
    FluentQt::CheckBox *m_wavePaused = nullptr;
    FluentQt::CheckBox *m_lockX = nullptr;
    FluentQt::CheckBox *m_lockY = nullptr;
    FluentQt::TableWidget *m_parameters = nullptr;
    FluentQt::CheckBox *m_autoParameter = nullptr;
    SeekFreeImageView *m_imageView = nullptr;
    FluentQt::ComboBox *m_imageMode = nullptr;
    FluentQt::ComboBox *m_videoSpeed = nullptr;
    FluentQt::CheckBox *m_imagePaused = nullptr;
    FluentQt::CheckBox *m_showBoundaries = nullptr;
    FluentQt::CheckBox *m_thresholdEnabled = nullptr;
    FluentQt::Slider *m_threshold = nullptr;
    FluentQt::Slider *m_videoSlider = nullptr;
    FluentQt::CaptionLabel *m_imageInfo = nullptr;
    FluentQt::CaptionLabel *m_pixelInfo = nullptr;
    QAbstractButton *m_recordButton = nullptr;
    QAbstractButton *m_playButton = nullptr;
    QAbstractButton *m_windowButton = nullptr;
    QAbstractButton *m_pinButton = nullptr;
    SeekFree::CameraFrame m_cameraFrame;
    QImage m_frozenImage;
    QImage m_picture;
    QImage m_videoImage;
    QFile m_recordFile;
    QFile m_videoFile;
    QVector<qint64> m_videoOffsets;
    QVector<qint64> m_videoTimes;
    QTimer m_refreshTimer;
    QTimer m_videoTimer;
    QElapsedTimer m_clock;
    qint64 m_imageTime = 0;
    qint64 m_recordStart = 0;
    quint64 m_imageSequence = 0;
    quint64 m_recordedSequence = 0;
    quint64 m_receivedBytes = 0;
    quint64 m_rateBytes = 0;
    quint64 m_rateFrames = 0;
    qint64 m_rateTime = 0;
    double m_fps = 0;
    double m_bytesPerSecond = 0;
    qint64 m_nextSample = 0;
    int m_rotation = 0;
    bool m_connected = false;
    bool m_imageDirty = false;
    bool m_showAllWave = false;
    std::array<double, 16> m_latestValues;
    bool m_waveDirty = false;
};
