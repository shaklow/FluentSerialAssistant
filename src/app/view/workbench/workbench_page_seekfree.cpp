#include "app/view/muted_text.h"
#include "app/view/seekfree_window.h"
#include "app/view/workbench/workbench_page_internal.h"

#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QStackedWidget>

void WorkbenchPage::showSeekFreeWindow()
{
    if (!m_seekfreeWindow) {
        m_seekfreeWindow = new SeekFreeWindow(this);
        m_seekfreeWindow->setEmbedded(true);
        m_seekfreeLayout->addWidget(m_seekfreeWindow);
        connect(m_seekfreeWindow, &SeekFreeWindow::floatingRequested, this, &WorkbenchPage::toggleSeekFreePopout);
        connect(m_seekfreeWindow, &SeekFreeWindow::sendRequested, this,
                [this](const QByteArray &bytes, const QString &source) {
                    QString error;
                    if (!controlSendBytes(bytes, source, &error))
                        m_seekfreeWindow->reportError(error);
                });
    }
    m_seekfreeWindow->setConnection(m_serial.isOpen(), m_serial.portName());
    const QSignalBlocker blocker(m_workspaceSwitch);
    m_workspaceSwitch->setCurrentItem(QStringLiteral("seekfree"));
    m_workspaceStack->setCurrentIndex(1);
    m_seekfreeWindow->show();
    if (m_seekfreePopout) {
        m_seekfreePopout->showNormal();
        m_seekfreePopout->raise();
        m_seekfreePopout->activateWindow();
    }
}

void WorkbenchPage::toggleSeekFreePopout()
{
    if (m_seekfreePopout) {
        m_seekfreePopout->close();
        return;
    }
    auto *dialog = new QDialog(this, Qt::Window);
    dialog->setObjectName(QStringLiteral("seekfreeToolsPopout"));
    dialog->setWindowTitle(AppI18n::text("逐飞工具"));
    m_seekfreePopout = dialog;
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    m_seekfreeLayout->removeWidget(m_seekfreeWindow);
    layout->addWidget(m_seekfreeWindow);
    m_seekfreeWindow->setEmbedded(false);
    m_seekfreePlaceholder->show();
    connect(dialog, &QDialog::finished, this, [this, dialog]() {
        if (dialog->property("seekfreeRestored").toBool())
            return;
        dialog->setProperty("seekfreeRestored", true);
        m_seekfreePopout = nullptr;
        m_seekfreeLayout->addWidget(m_seekfreeWindow);
        m_seekfreeWindow->setEmbedded(true);
        m_seekfreePlaceholder->hide();
        m_seekfreeWindow->show();
        const QSignalBlocker blocker(m_workspaceSwitch);
        m_workspaceSwitch->setCurrentItem(QStringLiteral("seekfree"));
        m_workspaceStack->setCurrentIndex(1);
        dialog->deleteLater();
    });
    dialog->resize(1180, 760);
    m_seekfreeWindow->show();
    dialog->show();
}

void WorkbenchPage::showNetworkConnectionDialog()
{
    using AppI18n::text;
    FluentQt::Dialog dialog(text("网络连接"), QString(), this);
    dialog.setObjectName(QStringLiteral("networkConnectionDialog"));
    dialog.setWindowTitle(text("网络连接"));
    auto *root = dialog.textLayout();
    dialog.contentLabel()->hide();
    dialog.setTitleBarVisible(false);
    dialog.yesButton()->setText(text("连接"));
    dialog.cancelButton()->setText(text("取消"));
    auto *form = new QFormLayout;
    auto *mode = new FluentQt::ComboBox(&dialog);
    mode->addItem(QStringLiteral("TCP Client"), QIcon(), QStringLiteral("tcp"));
    mode->addItem(QStringLiteral("TCP Server"), QIcon(), QStringLiteral("tcp-listen"));
    mode->addItem(QStringLiteral("UDP"), QIcon(), QStringLiteral("udp"));
    auto *host = new FluentQt::LineEdit(QStringLiteral("127.0.0.1"), &dialog);
    auto *port = new FluentQt::SpinBox(&dialog);
    port->setRange(1, 65535);
    port->setValue(8080);
    auto *localPort = new FluentQt::SpinBox(&dialog);
    localPort->setRange(0, 65535);
    localPort->setSpecialValueText(QStringLiteral("Auto"));
    auto *bind = new FluentQt::LineEdit(QStringLiteral("0.0.0.0"), &dialog);
    form->addRow(new FluentQt::BodyLabel(text("连接方式"), &dialog), mode);
    form->addRow(new FluentQt::BodyLabel(text("地址 / 主机名"), &dialog), host);
    form->addRow(new FluentQt::BodyLabel(text("端口"), &dialog), port);
    form->addRow(new FluentQt::BodyLabel(text("UDP 本地地址"), &dialog), bind);
    form->addRow(new FluentQt::BodyLabel(text("UDP 本地端口"), &dialog), localPort);
    root->addLayout(form);
    auto *hint = new FluentQt::CaptionLabel(
        text("TCP 客户端填写远端地址；TCP 服务端填写本地监听地址。UDP 使用数字 IP 地址。"), &dialog);
    hint->setWordWrap(true);
    root->addWidget(hint);
    AppSettings settings;
    const QUrl previous(settings.value(QStringLiteral("seekfree/networkEndpoint")).toString());
    if (previous.isValid() && !previous.host().isEmpty()) {
        mode->setCurrentIndex(qMax(0, mode->findData(previous.scheme())));
        host->setText(previous.host());
        port->setValue(previous.port(8080));
        const QUrlQuery query(previous);
        if (query.hasQueryItem(QStringLiteral("local")))
            localPort->setValue(query.queryItemValue(QStringLiteral("local")).toInt());
        if (query.hasQueryItem(QStringLiteral("bind")))
            bind->setText(query.queryItemValue(QStringLiteral("bind")));
    }
    const auto updateMode = [mode, localPort, bind, form]() {
        const bool udp = mode->currentData().toString() == QLatin1String("udp");
        localPort->setEnabled(udp);
        bind->setEnabled(udp);
        form->labelForField(localPort)->setEnabled(udp);
        form->labelForField(bind)->setEnabled(udp);
    };
    connect(mode, &FluentQt::ComboBox::currentIndexChanged, &dialog, updateMode);
    updateMode();
    mode->setObjectName(QStringLiteral("networkTransport"));
    host->setObjectName(QStringLiteral("networkHost"));
    port->setObjectName(QStringLiteral("networkRemotePort"));
    bind->setObjectName(QStringLiteral("networkBindAddress"));
    localPort->setObjectName(QStringLiteral("networkLocalPort"));
    const QList<QWidget *> fields = {mode, host, port, bind, localPort};
    for (auto *field : fields) {
        field->setFixedHeight(32);
        field->setMinimumWidth(300);
    }
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(12);
    AppUi::setMutedTextColor(hint);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QUrl endpoint;
    endpoint.setScheme(mode->currentData().toString());
    endpoint.setHost(host->text().trimmed());
    endpoint.setPort(port->value());
    if (endpoint.scheme() == QLatin1String("udp")) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("local"), QString::number(localPort->value()));
        query.addQueryItem(QStringLiteral("bind"), bind->text().trimmed());
        endpoint.setQuery(query);
    }
    SerialPortConfig config;
    config.portName = endpoint.toString();
    QString error;
    if (!controlConnect(config, &error)) {
        showError(text("连接失败"), error);
        return;
    }
    settings.setValue(QStringLiteral("seekfree/networkEndpoint"), config.portName);
}
