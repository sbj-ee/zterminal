#include "SerialSettingsWidget.hpp"

#include "SessionDialogFields.hpp"

#include "SerialBackend.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

namespace zterminal {

using sessiondialog::lineEdit;
using sessiondialog::secretEdit;

SerialSettingsWidget::SerialSettingsWidget(QWidget *parent)
    : QGroupBox(QStringLiteral("Serial"), parent)
{
    setObjectName(QStringLiteral("serialGroup"));
    auto *serForm = new QFormLayout(this);
    auto *devRow = new QHBoxLayout;
    m_device = new QComboBox;
    m_device->setObjectName(QStringLiteral("serialDevice"));
    m_device->setEditable(true);
    m_device->setInsertPolicy(QComboBox::NoInsert);
    m_device->lineEdit()->setPlaceholderText(QStringLiteral("/dev/ttyUSB0"));
    m_device->setMinimumContentsLength(16);
    auto *rescan = new QPushButton(QStringLiteral("Rescan"));
    rescan->setObjectName(QStringLiteral("rescanPorts"));
    rescan->setAutoDefault(false);
    connect(rescan, &QPushButton::clicked, this, &SerialSettingsWidget::refreshPorts);
    devRow->addWidget(m_device, 1);
    devRow->addWidget(rescan);
    serForm->addRow(QStringLiteral("Device:"), devRow);
    m_baud = new QComboBox;
    m_baud->setObjectName(QStringLiteral("baudRate"));
    m_baud->setEditable(true);
    for (int b : {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600}) {
        m_baud->addItem(QString::number(b));
    }
    m_baud->setValidator(new QIntValidator(50, 4000000, m_baud));
    auto *lineRow = new QHBoxLayout;
    m_dataBits = new QComboBox;
    m_dataBits->setObjectName(QStringLiteral("dataBits"));
    for (int d : {8, 7, 6, 5}) {
        m_dataBits->addItem(QString::number(d), d);
    }
    m_parity = new QComboBox;
    m_parity->setObjectName(QStringLiteral("parity"));
    for (const auto &[label, id] : {std::pair{"None", "none"}, {"Even", "even"}, {"Odd", "odd"}, {"Mark", "mark"}, {"Space", "space"}}) {
        m_parity->addItem(QString::fromLatin1(label), QString::fromLatin1(id));
    }
    m_stopBits = new QComboBox;
    m_stopBits->setObjectName(QStringLiteral("stopBits"));
    m_stopBits->addItem(QStringLiteral("1"), 1);
    m_stopBits->addItem(QStringLiteral("2"), 2);
    lineRow->addWidget(m_baud, 2);
    lineRow->addWidget(new QLabel(QStringLiteral("Data")));
    lineRow->addWidget(m_dataBits);
    lineRow->addWidget(new QLabel(QStringLiteral("Parity")));
    lineRow->addWidget(m_parity);
    lineRow->addWidget(new QLabel(QStringLiteral("Stop")));
    lineRow->addWidget(m_stopBits);
    serForm->addRow(QStringLiteral("Baud:"), lineRow);
    m_flow = new QComboBox;
    m_flow->setObjectName(QStringLiteral("flowControl"));
    m_flow->addItem(QStringLiteral("None"), QStringLiteral("none"));
    m_flow->addItem(QStringLiteral("RTS/CTS (hardware)"), QStringLiteral("rtscts"));
    m_flow->addItem(QStringLiteral("XON/XOFF (software)"), QStringLiteral("xonxoff"));
    serForm->addRow(QStringLiteral("Flow control:"), m_flow);
    auto *keyRow2 = new QHBoxLayout;
    m_enter = new QComboBox;
    m_enter->setObjectName(QStringLiteral("enterSends"));
    m_enter->addItem(QStringLiteral("CR"), QStringLiteral("cr"));
    m_enter->addItem(QStringLiteral("CR+LF"), QStringLiteral("crlf"));
    m_enter->addItem(QStringLiteral("LF"), QStringLiteral("lf"));
    m_localEcho = new QCheckBox(QStringLiteral("Local echo"));
    m_localEcho->setObjectName(QStringLiteral("localEcho"));
    keyRow2->addWidget(m_enter);
    keyRow2->addSpacing(12);
    keyRow2->addWidget(m_localEcho);
    keyRow2->addStretch(1);
    serForm->addRow(QStringLiteral("Enter sends:"), keyRow2);
    auto *paceRow = new QHBoxLayout;
    m_charDelay = new QSpinBox;
    m_charDelay->setObjectName(QStringLiteral("charDelayMs"));
    m_charDelay->setRange(0, 1000);
    m_charDelay->setSuffix(QStringLiteral(" ms/char"));
    m_lineDelay = new QSpinBox;
    m_lineDelay->setObjectName(QStringLiteral("lineDelayMs"));
    m_lineDelay->setRange(0, 10000);
    m_lineDelay->setSingleStep(50);
    m_lineDelay->setSuffix(QStringLiteral(" ms/line"));
    paceRow->addWidget(m_charDelay);
    paceRow->addWidget(m_lineDelay);
    serForm->addRow(QStringLiteral("Paste pacing:"), paceRow);
    m_breakMs = new QSpinBox;
    m_breakMs->setObjectName(QStringLiteral("breakMs"));
    m_breakMs->setRange(10, 5000);
    m_breakMs->setSingleStep(50);
    m_breakMs->setSuffix(QStringLiteral(" ms"));
    serForm->addRow(QStringLiteral("Send Break:"), m_breakMs);
    m_loginUser = lineEdit("loginUser", QStringLiteral("(none)"));
    m_loginUser->setToolTip(QStringLiteral("For Session > Send Stored Login"));
    serForm->addRow(QStringLiteral("Login user:"), m_loginUser);
    m_loginPassword = secretEdit("loginPassword");
    serForm->addRow(QStringLiteral("Login password:"), m_loginPassword);
    auto *paceNote = new QLabel(QStringLiteral(
        "<small>Pacing slows pastes for consoles that drop characters (e.g. Cisco: 5 ms/char, 100 ms/line).</small>"));
    serForm->addRow(paceNote);
    refreshPorts();
}

void SerialSettingsWidget::refreshPorts()
{
    const QString current = m_device->currentText();
    m_device->clear();
    m_device->addItems(SerialBackend::availablePorts());
    m_device->setCurrentText(current);
}

} // namespace zterminal
