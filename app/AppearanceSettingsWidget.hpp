#pragma once

#include <QGroupBox>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QSpinBox;

namespace zterminal {

// "Appearance for this session" section of the Sessions dialog: optional
// per-session font (family and size) and colour scheme.
class AppearanceSettingsWidget : public QGroupBox
{
    Q_OBJECT
public:
    explicit AppearanceSettingsWidget(QWidget *parent = nullptr);

    QCheckBox *m_overrideFont = nullptr;
    QFontComboBox *m_font = nullptr;
    QSpinBox *m_fontSize = nullptr;
    QComboBox *m_scheme = nullptr;
};

} // namespace zterminal
