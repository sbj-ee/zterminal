#include "AppearanceSettingsWidget.hpp"

#include "ColorScheme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QSpinBox>

namespace zterminal {

AppearanceSettingsWidget::AppearanceSettingsWidget(QWidget *parent)
    : QGroupBox(QStringLiteral("Appearance for this session"), parent)
{
    
    auto *lookForm = new QFormLayout(this);
    m_overrideFont = new QCheckBox(QStringLiteral("Use a different font"));
    m_overrideFont->setObjectName(QStringLiteral("overrideFont"));
    lookForm->addRow(m_overrideFont);
    m_font = new QFontComboBox;
    m_font->setObjectName(QStringLiteral("fontFamily"));
    m_font->setFontFilters(QFontComboBox::MonospacedFonts);
    m_fontSize = new QSpinBox;
    m_fontSize->setObjectName(QStringLiteral("fontSize"));
    m_fontSize->setRange(0, 48);
    m_fontSize->setSpecialValueText(QStringLiteral("Default"));
    auto *fontRow = new QHBoxLayout;
    fontRow->addWidget(m_font, 1);
    fontRow->addWidget(m_fontSize);
    lookForm->addRow(QStringLiteral("Font:"), fontRow);
    m_scheme = new QComboBox;
    m_scheme->setObjectName(QStringLiteral("colorScheme"));
    m_scheme->addItem(QStringLiteral("Default (Preferences)"), QString());
    for (const ColorScheme &cs : ColorScheme::all()) {
        m_scheme->addItem(cs.name, cs.id);
    }
    lookForm->addRow(QStringLiteral("Color scheme:"), m_scheme);
}

} // namespace zterminal
