#include "app/view/raw_data_view.h"

#include "app/core/app_i18n.h"
#include "app/view/muted_text.h"

#include <FluentQtWidgets/FluentQtWidgets.h>
#include <QtCore/QAbstractTableModel>
#include <QtGui/QClipboard>
#include <QtGui/QFontDatabase>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace {
constexpr int BytesPerRow = 16;
constexpr int ByteLimit = 64 * 1024;

QString ascii(const QByteArray &bytes)
{
    QString text;
    text.reserve(bytes.size());
    for (unsigned char byte : bytes)
        text += QLatin1Char(byte >= 32 && byte <= 126 ? char(byte) : '.');
    return text;
}
} // namespace

class RawByteModel : public QAbstractTableModel
{
  public:
    using QAbstractTableModel::QAbstractTableModel;

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : int((m_bytes.size() + BytesPerRow - 1) / BytesPerRow);
    }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : 3; }
    QByteArray bytes(int row) const { return m_bytes.mid(qsizetype(row) * BytesPerRow, BytesPerRow); }
    qint64 offset() const { return m_offset; }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || role != Qt::DisplayRole)
            return {};
        if (index.column() == 0)
            return QStringLiteral("%1").arg(m_offset + index.row() * BytesPerRow, 8, 16, QLatin1Char('0')).toUpper();
        const QByteArray row = bytes(index.row());
        return index.column() == 1 ? QString::fromLatin1(row.toHex(' ').toUpper()) : ascii(row);
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
            return {};
        return section == 0   ? AppI18n::text("字节偏移")
               : section == 1 ? QStringLiteral("HEX")
                              : QStringLiteral("ASCII");
    }
    bool setStream(const QByteArray &bytes, qint64 offset, bool reset)
    {
        if (reset || offset != m_offset) {
            beginResetModel();
            m_bytes = bytes;
            m_offset = offset;
            endResetModel();
            return true;
        }
        if (bytes.size() == m_bytes.size())
            return false;

        const auto oldSize = m_bytes.size();
        const int oldRows = rowCount();
        const int newRows = int((bytes.size() + BytesPerRow - 1) / BytesPerRow);
        if (newRows > oldRows)
            beginInsertRows({}, oldRows, newRows - 1);
        m_bytes = bytes;
        if (newRows > oldRows)
            endInsertRows();
        if (oldSize % BytesPerRow != 0)
            emit dataChanged(index(oldRows - 1, 1), index(oldRows - 1, 2));
        return true;
    }

  private:
    QByteArray m_bytes;
    qint64 m_offset = 0;
};

RawDataView::RawDataView(QWidget *parent) : QWidget(parent)
{
    using namespace FluentQt;
    setObjectName(QStringLiteral("rawDataView"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);
    auto *bar = new QHBoxLayout;
    auto *direction = new SegmentedWidget(this);
    direction->setObjectName(QStringLiteral("rawDataDirection"));
    direction->addItem(QStringLiteral("rx"), AppI18n::text("接收"));
    direction->addItem(QStringLiteral("tx"), AppI18n::text("发送"));
    direction->setCurrentItem(QStringLiteral("rx"));
    bar->addWidget(direction);
    auto *limit = new CaptionLabel(AppI18n::text("各方向最近 64 KiB"), this);
    AppUi::setMutedTextColor(limit);
    bar->addWidget(limit);
    bar->addStretch();
    for (bool asHex : {true, false}) {
        auto *copy = new PushButton(AppI18n::text(asHex ? "复制 HEX" : "复制 ASCII"), this);
        copy->setObjectName(asHex ? QStringLiteral("rawDataCopyHex") : QStringLiteral("rawDataCopyAscii"));
        copy->setFixedHeight(32);
        bar->addWidget(copy);
        connect(copy, &PushButton::clicked, this, [this, asHex]() { copySelection(asHex); });
    }
    root->addLayout(bar);

    m_table = new TableView(this);
    m_table->setObjectName(QStringLiteral("rawByteTable"));
    m_table->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_table->setBorderVisible(true);
    m_table->setBorderRadius(6);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setWordWrap(false);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(26);
    m_model = new RawByteModel(m_table);
    m_table->setModel(m_model);
    auto *header = m_table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Fixed);
    const int digit = m_table->fontMetrics().horizontalAdvance(QLatin1Char('0'));
    header->resizeSection(0, qMax(108, 8 * digit + 32));
    header->resizeSection(1, 47 * digit + 24);
    header->resizeSection(2, 16 * digit + 24);
    header->setStretchLastSection(true);
    root->addWidget(m_table, 1);

    connect(direction, &SegmentedWidget::currentItemChanged, this, [this](const QString &key) {
        m_direction = key == QLatin1String("tx") ? 1 : 0;
        refresh(true);
    });
    connect(FluentConfig::instance(), &FluentConfig::localeNameChanged, m_model,
            [this]() { emit m_model->headerDataChanged(Qt::Horizontal, 0, 2); });
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(100);
    connect(&m_refresh, &QTimer::timeout, this, [this]() {
        if (isVisible() && !m_paused)
            refresh();
    });
}

void RawDataView::append(const QByteArray &data, bool outgoing)
{
    auto &stream = m_streams[outgoing ? 1 : 0];
    const qsizetype excess = stream.bytes.size() + data.size() - ByteLimit;
    const qsizetype drop = excess > 0 ? ((excess + BytesPerRow - 1) / BytesPerRow) * BytesPerRow : 0;
    const qsizetype oldDrop = qMin(drop, stream.bytes.size());
    stream.bytes.remove(0, oldDrop);
    stream.bytes.append(data.constData() + (drop - oldDrop), data.size() - (drop - oldDrop));
    stream.offset += drop;
    if (int(outgoing) == m_direction)
        scheduleRefresh();
}

void RawDataView::clear()
{
    m_streams = {};
    refresh(true);
}

void RawDataView::setPaused(bool paused)
{
    m_paused = paused;
    if (!paused)
        scheduleRefresh();
}

void RawDataView::setAutoScroll(bool enabled)
{
    m_autoScroll = enabled;
    if (enabled && isVisible())
        m_table->scrollToBottom();
}

void RawDataView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!m_paused)
        refresh();
}

void RawDataView::scheduleRefresh()
{
    if (isVisible() && !m_paused && !m_refresh.isActive())
        m_refresh.start();
}

void RawDataView::refresh(bool directionChanged)
{
    const auto &stream = m_streams[m_direction];
    const int firstRow = qMax(0, m_table->rowAt(0));
    const auto anchor = m_model->offset() + qint64(firstRow) * BytesPerRow;
    if (!m_model->setStream(stream.bytes, stream.offset, directionChanged))
        return;
    if (m_autoScroll) {
        m_table->scrollToBottom();
    } else if (!directionChanged && m_model->rowCount()) {
        const int row = int(std::clamp<qint64>((anchor - stream.offset) / BytesPerRow, 0, m_model->rowCount() - 1));
        m_table->scrollTo(m_model->index(row, 0), QAbstractItemView::PositionAtTop);
    }
}

void RawDataView::copySelection(bool asHex)
{
    auto rows = m_table->selectionModel()->selectedRows();
    if (rows.isEmpty())
        return;
    std::sort(rows.begin(), rows.end(), [](const QModelIndex &a, const QModelIndex &b) { return a.row() < b.row(); });
    QStringList lines;
    for (const auto &row : rows) {
        const auto bytes = m_model->bytes(row.row());
        lines.append(asHex ? QString::fromLatin1(bytes.toHex(' ').toUpper()) : ascii(bytes));
    }
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
}
