#include "AppearanceSettingsWidget.hpp"

#include "ColorScheme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionSpinBox>

#include <algorithm>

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
    // Long family names must not squeeze the size box next to it.
    m_font->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_font->setMinimumContentsLength(10);
    m_font->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_fontSize = new QSpinBox;
    m_fontSize->setObjectName(QStringLiteral("fontSize"));
    m_fontSize->setRange(0, 48);
    m_fontSize->setSpecialValueText(QStringLiteral("Default"));
    // Size the box for its widest text ("Default") plus the style's frame and
    // up/down buttons, so the text is never clipped (seen on macOS).
    {
        const QFontMetrics fm = m_fontSize->fontMetrics();
        const int textWidth = std::max({fm.horizontalAdvance(m_fontSize->specialValueText()),
                                        fm.horizontalAdvance(QStringLiteral("48")),
                                        fm.horizontalAdvance(QStringLiteral("00"))});
        QStyleOptionSpinBox opt;
        opt.initFrom(m_fontSize);
        opt.frame = m_fontSize->hasFrame();
        opt.buttonSymbols = m_fontSize->buttonSymbols();
        const QSize content(textWidth + fm.averageCharWidth(), fm.height());
        const int w = m_fontSize->style()->sizeFromContents(QStyle::CT_SpinBox, &opt, content, m_fontSize).width();
        m_fontSize->setMinimumWidth(std::max(w, m_fontSize->sizeHint().width()));
        m_fontSize->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    }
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
