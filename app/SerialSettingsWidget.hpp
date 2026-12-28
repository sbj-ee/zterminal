#pragma once

#include <QGroupBox>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

namespace zterminal {

// "Serial" section of the Sessions dialog: device (with Rescan), baud rate,
// data bits, parity, stop bits, flow control, Enter key, local echo, paste
// pacing, break length and the stored login for Send Stored Login.
class SerialSettingsWidget : public QGroupBox
{
    Q_OBJECT
public:
    explicit SerialSettingsWidget(QWidget *parent = nullptr);

    // Refills the device list from the available serial ports, keeping the
    // current text.
    void refreshPorts();

    QComboBox *m_device = nullptr;
    QComboBox *m_baud = nullptr;
    QComboBox *m_dataBits = nullptr;
    QComboBox *m_parity = nullptr;
    QComboBox *m_stopBits = nullptr;
    QComboBox *m_flow = nullptr;
    QComboBox *m_enter = nullptr;
    QCheckBox *m_localEcho = nullptr;
    QSpinBox *m_charDelay = nullptr;
    QSpinBox *m_lineDelay = nullptr;
    QSpinBox *m_breakMs = nullptr;
    QLineEdit *m_loginUser = nullptr;
    QLineEdit *m_loginPassword = nullptr;
};

} // namespace zterminal
