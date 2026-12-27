#pragma once

#include <array>
#include <algorithm>
#include <vector>
#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QIcon>
#include <QColor>
#include <QSlider>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include "plugin.h"

namespace SubSeparator {

// All four pages belong to the same popup. Switching pages never rebuilds
// the controls or writes a setting. Only explicit navigation is remembered.
class QuickPages final : public QObject {
public:
    enum Page { Visual, Organization, Keys, Advanced, Count };
    QScrollArea* const area;
    QWidget* const body;
    std::array<QWidget*, Count> pages{};
    std::array<QVBoxLayout*, Count> columns{};
    std::array<QPushButton*, Count> tabs{};
    QLineEdit* const search;
    QToolButton* const resetPage;
    QTimer* const refit;
    int current() const { return m_active; }

    QuickPages(QWidget* container, QVBoxLayout* outer, QToolButton* pageButton,
               MOBase::IOrganizer* host, const QColor& foreground, const QColor& surface, const QColor& edge)
        : QObject(container), area(new QScrollArea(container)), body(new QWidget),
          search(new QLineEdit(body)), resetPage(pageButton), refit(new QTimer(this)), m_host(host) {
        refit->setSingleShot(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setWidgetResizable(true);
        area->setFocusPolicy(Qt::NoFocus);
        area->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        area->setObjectName(QStringLiteral("essentialsPageScroll"));
        area->setStyleSheet(QStringLiteral("QScrollArea#essentialsPageScroll { background: transparent; border: 0; }"));
        area->viewport()->setAutoFillBackground(false);
        auto* row=new QHBoxLayout(body);
        area->setWidget(body);
        body->setAutoFillBackground(false);
        outer->addWidget(area,1);
        row->setContentsMargins(0,4,0,4);
        row->setSpacing(14);
        auto* rail=new QVBoxLayout;
        rail->setContentsMargins(0,0,0,0);
        rail->setSpacing(5);
        row->addLayout(rail);
        auto* rule=new QFrame(body);
        rule->setFixedWidth(1);
        rule->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(edge.name()));
        row->addWidget(rule);
        auto* content=new QVBoxLayout;
        content->setContentsMargins(0,0,0,0);
        content->setSpacing(0);
        row->addLayout(content,1);
        auto accent=container->palette().color(QPalette::Highlight);
        const auto tint=[&](const QColor& ink,int inkPercent) {
            const auto channel=[inkPercent](int a,int b){return (inkPercent*a+(100-inkPercent)*b)/100;};
            return QColor(channel(ink.red(),surface.red()),channel(ink.green(),surface.green()),
                          channel(ink.blue(),surface.blue())).name();
        };
        const auto tabStyle=QStringLiteral(
            "QPushButton { text-align:left; color:%1; padding:8px 9px; border:1px solid transparent; border-radius:7px; background:transparent; }"
            "QPushButton:hover { background:%2; }"
            "QPushButton:checked { background:%3; border-color:%4; }"
            "QPushButton:focus { border-color:%5; }")
            .arg(foreground.name(),tint(foreground,8),tint(accent,24),tint(accent,58),accent.name());
        search->setObjectName(QStringLiteral("essentialsSearch"));
        search->setPlaceholderText(tr("Find a setting"));
        search->setAccessibleName(tr("Search settings"));
        search->setClearButtonEnabled(true);
        search->setMaxLength(96);
        search->setStyleSheet(QStringLiteral(
            "QLineEdit { border:1px solid %1; border-radius:6px; color:%2; background:%3; padding:6px 8px; }"
            "QLineEdit:focus { border-color:%4; }").arg(edge.name(),foreground.name(),tint(foreground,5),accent.name()));
        search->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        rail->addWidget(search);
        rail->addSpacing(6);
        const std::array<QString,Count> titles{tr("Visual Layout"),tr("Organization"),tr("Keybinds"),tr("Advanced")};
        const std::array<QString,Count> descriptions{
            tr("Adjust guide lines, spacing and separator markers."),
            tr("Choose how groups move, nest and detach."),
            tr("Customize shortcuts for the mod list."),
            tr("Choose how item counts appear and check the active profile.")};
        const int iconSize=std::max(16,search->fontMetrics().height());
        int railWidth=search->fontMetrics().horizontalAdvance(search->placeholderText())+44;
        for (int i=0;i<Count;++i) {
            auto* tab=new QPushButton(navIcon(i,foreground),titles[i],body);
            tabs[i]=tab;
            tab->setAccessibleName(titles[i]);
            tab->setIconSize(QSize(iconSize,iconSize));
            tab->setCheckable(true);
            tab->setAutoDefault(false);
            tab->setStyleSheet(tabStyle);
            tab->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
            railWidth=std::max(railWidth,tab->fontMetrics().horizontalAdvance(titles[i])+iconSize+42);
            rail->addWidget(tab);
            auto* page=new QWidget(body);
            pages[i]=page;
            page->setAccessibleName(titles[i]);
            auto* pageLayout=new QVBoxLayout(page);
            columns[i]=pageLayout;
            pageLayout->setContentsMargins(1,0,1,0);
            pageLayout->setSpacing(7);
            pageLayout->setAlignment(Qt::AlignTop);
            content->addWidget(page);
            auto* title=new QLabel(titles[i],page);
            auto titleFont=title->font();
            titleFont.setBold(true);
            title->setFont(titleFont);
            pageLayout->addWidget(title);
            auto* description=new QLabel(descriptions[i],page);
            description->setWordWrap(true);
            description->setStyleSheet(QStringLiteral("color:%1; background:transparent;").arg(tint(foreground,75)));
            pageLayout->addWidget(description);
            pageLayout->addSpacing(5);
            connect(tab,&QPushButton::clicked,this,[this,i](){ select(i,true); });
        }
        for (auto* tab:tabs) tab->setFixedWidth(railWidth);
        search->setFixedWidth(railWidth);
        rail->addStretch(1);
        m_railWidth=railWidth+row->spacing()*2+rule->width();
        m_noMatch=new QLabel(tr("No matching settings. Try another word."),body);
        m_noMatch->setWordWrap(true);
        m_noMatch->setMinimumHeight(8*search->fontMetrics().lineSpacing());
        m_noMatch->setAlignment(Qt::AlignCenter);
        content->addWidget(m_noMatch);
        m_noMatch->hide();
        resetPage->setToolButtonStyle(Qt::ToolButtonTextOnly);
        resetPage->setToolTip(tr("Click twice to reset this page. Right-click a setting to reset it individually."));
        resetPage->setMinimumWidth(resetPage->fontMetrics().horizontalAdvance(tr("Confirm reset"))+24);
        disarm();
        m_disarmTimer.setSingleShot(true);
        connect(&m_disarmTimer,&QTimer::timeout,this,[this](){disarm();});
    }

    void disarm() {
        m_disarmTimer.stop();
        resetPage->setText(tr("Reset page"));
        resetPage->setAccessibleName(tr("Reset current page"));
    }
    bool confirmed() {
        if (m_active<0) return false;
        if (!m_disarmTimer.isActive()) {
            resetPage->setText(tr("Confirm reset"));
            resetPage->setAccessibleName(tr("Confirm page reset"));
            m_disarmTimer.start(5000);
            return false;
        }
        disarm();
        return true;
    }

    // Index live captions and editor labels. Search retains neighbouring
    // settings for context and only highlights matching control labels.
    void finish() {
        for (int i=0;i<Count;++i) {
            for (auto* caption:pages[i]->findChildren<QLabel*>()) {
                if (!caption->buddy()) continue;
                auto words=caption->text();
                auto* editor=caption->buddy();
                const auto setting=editor->property("essentialsSettingKey").toString().mid(3);
                words+=QStringLiteral(" ")+setting;
                words+=QStringLiteral(" ")+editor->property("essentialsFadeRangeKey").toString().mid(3);
                // A dependent control may be hidden. Include its controlling choice.
                if (setting.endsWith(QStringLiteral("FadeLength"))) words+=tr(" range");
                if (setting==QStringLiteral("adjacentSubSeparatorBoundary")) words+=tr(" adaptive transition");
                words+=QStringLiteral(" ")+editor->property("essentialsSearchTerms").toString();
                if (qobject_cast<QComboBox*>(editor) || qobject_cast<QSlider*>(editor))
                    editor->installEventFilter(this);
                words+=QStringLiteral(" ")+editor->property("essentialsKeybind").toString().mid(3);
                if (auto* combo=qobject_cast<QComboBox*>(caption->buddy()))
                    for (int k=0;k<combo->count();++k) words+=QStringLiteral(" ")+combo->itemText(k);
                m_targets.push_back({i,caption,words});
            }
            for (auto* option:pages[i]->findChildren<QCheckBox*>())
                m_targets.push_back({i,option,option->text()});
        }
        m_saved=std::clamp(m_host->persistent(Plugin::NAME,rememberKey(),0).toInt(),0,Count-1);
        select(m_saved,false);
        connect(search,&QLineEdit::textChanged,this,[this](){filter();});
        connect(search,&QLineEdit::returnPressed,this,[this](){
            if (m_active>=0) select(m_active,true);
        });
    }

    int railWidth() const { return m_railWidth; }
    void scrollToResult() {
        if (m_result && m_result->isVisible()) area->ensureWidgetVisible(m_result,12,24);
    }
private:
    bool eventFilter(QObject* object,QEvent* e) override {
        // A short screen may put the pointer over an editor while scrolling.
        if (e->type()==QEvent::Wheel && area->verticalScrollBar()->isVisible()) {
            auto* combo=qobject_cast<QComboBox*>(object);
            if (combo || qobject_cast<QSlider*>(object)) {
                e->ignore();
                return true;
            }
        }
        return QObject::eventFilter(object,e);
    }
    struct Target { int page; QWidget* widget; QString words; };
    std::vector<Target> m_targets;
    MOBase::IOrganizer* m_host;
    QLabel* m_noMatch=nullptr;
    QWidget* m_result=nullptr;
    int m_active=-1, m_saved=0, m_railWidth=0;
    QTimer m_disarmTimer;
    static QString rememberKey() { return QStringLiteral("quickSettingsPage045"); }
    static QIcon navIcon(int page,const QColor& ink) {
        QPixmap glyph(40,40);
        glyph.fill(Qt::transparent);
        QPainter pen(&glyph);
        pen.setRenderHint(QPainter::Antialiasing);
        pen.scale(2,2);
        pen.setPen(QPen(ink,1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        if (page==Visual) {
            for (int y:{4,10,16}) {
                const int x=y==10 ? 13 : 7;
                pen.drawLine(2,y,x-2,y);
                pen.drawLine(x+2,y,18,y);
                pen.drawEllipse(QPoint(x,y),2,2);
            }
        } else if (page==Organization) {
            pen.drawRoundedRect(QRectF(2,2,5,5),1,1);
            pen.drawLine(4,7,4,16);
            for (int y:{10,16}) {
                pen.drawLine(4,y,11,y);
                pen.drawRoundedRect(QRectF(11,y-2,6,4),1,1);
            }
        } else if (page==Keys) {
            pen.drawRoundedRect(QRectF(1,4,18,12),2,2);
            for (int x:{4,8,12,16}) for(int y:{7,10}) pen.drawPoint(x,y);
            pen.drawLine(7,13,13,13);
        } else {
            pen.drawEllipse(QPoint(10,10),6,6);
            pen.drawEllipse(QPoint(10,10),2,2);
            for (int k=0;k<8;++k) {
                pen.drawLine(10,2,10,4);
                pen.translate(10,10);pen.rotate(45);pen.translate(-10,-10);
            }
        }
        pen.end();
        glyph.setDevicePixelRatio(2.0);
        return QIcon(glyph);
    }
    static bool matches(const QString& words,const QStringList& terms) {
        for (const auto& term:terms) if (!words.contains(term,Qt::CaseInsensitive)) return false;
        return true;
    }
    void filter() {
        const auto terms=search->text().simplified().split(QLatin1Char(' '),Qt::SkipEmptyParts);
        const std::array<QString,Count> hints{tr("spacing appearance lines"),tr("move grouping ownership"),
            tr("shortcuts hotkeys"),tr("profile revision diagnostic diagnostics build")};
        int first=-1;
        for (int i=0;i<Count;++i) {
            const auto context=tabs[i]->text()+QStringLiteral(" ")+hints[i];
            bool pageHit=matches(context,terms);
            for (auto& t:m_targets) if (t.page==i) {
                const bool hit=!terms.isEmpty() && matches(t.words+QStringLiteral(" ")+context,terms);
                pageHit=pageHit || hit;
                auto face=t.widget->font();
                if (face.underline()!=hit) {face.setUnderline(hit);t.widget->setFont(face);}
            }
            tabs[i]->setVisible(pageHit);
            if (pageHit && first<0) first=i;
        }
        select(terms.isEmpty() ? m_saved : first,false);
    }
    void select(int next,bool explicitChoice) {
        disarm();
        if (next>=0 && explicitChoice && m_saved!=next) {
            m_saved=next;
            m_host->setPersistent(Plugin::NAME,rememberKey(),m_saved,true);
        }
        m_active=next;
        for (int i=0;i<Count;++i) {
            pages[i]->setVisible(next==i);
            tabs[i]->setChecked(next==i);
        }
        resetPage->setEnabled(next>=0);
        m_noMatch->setVisible(next<0);
        m_result=nullptr;
        for (const auto& t:m_targets) {
            if (next==t.page && t.widget->font().underline() && t.widget->isVisibleTo(body)) {
                m_result=t.widget;
                break;
            }
        }
        area->horizontalScrollBar()->setValue(0);
        area->verticalScrollBar()->setValue(0);
        refit->start(0);
    }
};
} // namespace SubSeparator
