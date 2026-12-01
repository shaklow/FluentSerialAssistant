#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <array>

class RawByteModel;
namespace FluentQt {
class TableView;
}

class RawDataView : public QWidget
{
  public:
    explicit RawDataView(QWidget *parent);
    void append(const QByteArray &data, bool outgoing);
    void clear();
    void setPaused(bool paused);
    void setAutoScroll(bool enabled);

  protected:
    void showEvent(QShowEvent *event) override;

  private:
    void refresh(bool directionChanged = false);
    void scheduleRefresh();
    void copySelection(bool asHex);

    struct Stream
    {
        QByteArray bytes;
        qint64 offset = 0;
    };
    std::array<Stream, 2> m_streams;
    RawByteModel *m_model = nullptr;
    FluentQt::TableView *m_table = nullptr;
    QTimer m_refresh;
    int m_direction = 0;
    bool m_paused = false;
    bool m_autoScroll = true;
};
