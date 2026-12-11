#include "interface.h"

#include <QButtonGroup>
#include <QDialog>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QLocale>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QShortcut>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace {
constexpr int contentMinimumHeight = 120;
constexpr int cardPadding = 16;
constexpr int cardSpacing = 12;
constexpr int statusSpacing = 4;

constexpr auto interfaceStyle = R"(
    QWidget#assistant, QDialog#settingsDialog { background: #0c111a; color: #eef4fc; }
    QDialog#settingsDialog { border: 1px solid #354660; }
    QLabel#brand { color: #f3f7ff; font-size: 34px; font-weight: 700; }
    QLabel#subtitle { color: #abb9ca; font-size: 13px; }
    QWidget#mascot, QPlainTextEdit#exchange {
        background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #141e2e, stop:1 #0e1622);
        border: 1px solid #253448; border-radius: 22px;
    }
    QFrame#statusCard { background: #151e2b; border: 1px solid #2a394d; border-radius: 18px; }
    QLabel#statusTitle, QLabel#settingsTitle { color: #f3f7ff; font-size: 20px; font-weight: 700; }
    QLabel#detail, QLabel#shortcutLabel, QLabel#percent, QLabel#generationRate { color: #b7c8db; font-size: 13px; }
    QLabel#fieldLabel, QRadioButton { color: #edf4ff; font-size: 14px; }
    QLabel#fieldLabel { font-weight: 600; }
    QFrame#divider { background: #2a394d; }
    QLabel[key="true"] {
        background: #202c3d; color: #e2effd; border: 1px solid #3b506b;
        border-radius: 6px; padding: 3px 9px; font-size: 13px; font-weight: 600;
    }
    QPushButton, QPlainTextEdit {
        background: #172131; color: #eef4fc; border: 1px solid #354660;
        border-radius: 8px; padding: 8px 12px; font-size: 13px;
    }
    QPushButton:hover, QPushButton:checked { background: #203047; }
    QPushButton:pressed { background: #2a3d55; }
    QPushButton:focus, QPlainTextEdit:focus { border-color: #9de3ff; }
    QPushButton[iconOnly="true"] { padding: 0; }
    QPushButton[iconOnly="true"]:checked { border-color: #9de3ff; }
    QPlainTextEdit#exchange {
        padding: 14px; font-size: 14px; selection-background-color: #2c5e7d;
    }
    QScrollBar:vertical { width: 8px; background: transparent; margin: 4px 0; }
    QScrollBar::handle:vertical { background: #49617e; border-radius: 4px; min-height: 24px; }
    QScrollBar::handle:vertical:hover { background: #6a85a2; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    QRadioButton { spacing: 8px; padding: 3px 4px 3px 0; }
    QRadioButton::indicator {
        width: 12px; height: 12px; border: 1px solid #7c93ad;
        border-radius: 7px; background: #172131;
    }
    QRadioButton::indicator:checked { background: #9de3ff; border-color: #4d758f; }
    QPushButton[primary="true"], QPushButton#saveSettings {
        background: #9de3ff; color: #0b2433; border-color: #9de3ff; font-weight: 700;
    }
    QPushButton[primary="true"]:hover, QPushButton#saveSettings:hover { background: #c0efff; }
    QPushButton[primary="true"]:focus, QPushButton#saveSettings:focus { border-color: #ffffff; }
    QProgressBar#progress { background: #263a52; border: none; border-radius: 4px; }
    QProgressBar#progress::chunk { background: #9de3ff; border-radius: 4px; }
)";
}

class Mascot : public QWidget {
public:
    explicit Mascot(QWidget *parent) : QWidget(parent)
    {
        setObjectName("mascot");
        setAttribute(Qt::WA_StyledBackground);
        setMinimumHeight(contentMinimumHeight);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setAccent(const QColor &accent)
    {
        if (accent_ != accent) {
            accent_ = accent;
            rendered_ = QPixmap();
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const qreal dpr = devicePixelRatioF();
        const QSize pixels = size() * dpr;
        if (rendered_.size() != pixels || rendered_.devicePixelRatio() != dpr) {
            rendered_ = QPixmap(pixels);
            rendered_.setDevicePixelRatio(dpr);
            rendered_.fill(Qt::transparent);
            QPainter painter(&rendered_);
            draw(painter);
        }
        QPainter(this).drawPixmap(0, 0, rendered_);
    }

private:
    void draw(QPainter &painter)
    {
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        painter.setPen(QColor(132, 175, 216, 32));
        auto grid = rect().adjusted(16, 16, -16, -16);
        grid.setLeft(rect().center().x() - ((width() / 2 - 16) / 18) * 18);
        grid.setTop(rect().center().y() - ((height() / 2 - 16) / 18) * 18);
        for (int y = grid.top(); y <= grid.bottom(); y += 18) {
            for (int x = grid.left(); x <= grid.right(); x += 18) {
                painter.drawPoint(x, y);
            }
        }
        painter.translate(QRectF(rect()).center());
        const qreal scale = qMin(qMin(width() / 370.0, height() / 332.0), 1.3);
        painter.scale(scale, scale);

        auto tint = [this](int alpha) {
            QColor color = accent_;
            color.setAlpha(alpha);
            return color;
        };
        QRadialGradient glow(QPointF(0, 0), 174);
        glow.setColorAt(0, tint(59));
        glow.setColorAt(0.55, tint(22));
        glow.setColorAt(1, tint(0));
        painter.save();
        painter.scale(1.14, 0.88);
        painter.setPen(Qt::NoPen);
        painter.setBrush(glow);
        painter.drawEllipse(QPointF(0, 0), 174, 174);
        painter.restore();

        painter.setBrush(Qt::NoBrush);
        for (const int radius : {112, 137}) {
            painter.setPen(QPen(tint(radius == 137 ? 58 : 29), 1));
            painter.drawEllipse(QPointF(0, 0), radius, radius);
        }
        painter.setPen(QPen(tint(133), 2, Qt::SolidLine, Qt::RoundCap));
        const QRectF orbit(-137, -137, 274, 274);
        painter.drawArc(orbit, 29 * 16, 23 * 16);
        painter.drawArc(orbit, 209 * 16, 23 * 16);
        painter.setPen(QPen(tint(80), 1));
        painter.drawLine(QPointF(-167, 0), QPointF(-153, 0));
        painter.drawLine(QPointF(153, 0), QPointF(167, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint(180));
        painter.drawEllipse(QPointF(-137, 0), 3, 3);
        painter.drawEllipse(QPointF(137, 0), 3, 3);

        constexpr qreal mascotHeight = 316;
        const qreal mascotWidth = mascotHeight * image_.width() / image_.height();
        painter.drawPixmap(QRectF(-mascotWidth / 2, -mascotHeight / 2, mascotWidth, mascotHeight),
                           image_, image_.rect());
    }

    QPixmap rendered_;
    const QPixmap image_{":/assets/tars-mascot.png"};
    QColor accent_{"#91ddff"};
};

AssistantView::AssistantView(QWidget *parent) : QWidget(parent), mascot_(new Mascot(this))
{
    setObjectName("assistant");
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(interfaceStyle);
    setMinimumWidth(380);
    language_ = settings_.value("language").toString() == "en" ? Language::English : Language::French;

    auto *layout = new QVBoxLayout(this);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(16);

    auto *header = new QGridLayout;
    header->setColumnStretch(0, 1);
    header->setHorizontalSpacing(12);
    header->setVerticalSpacing(4);
    auto *brand = new QLabel("T.A.R.S.", this);
    brand->setObjectName("brand");
    subtitle_.setObjectName("subtitle");
    header->addWidget(brand, 0, 0);
    header->addWidget(&subtitle_, 1, 0, Qt::AlignVCenter);
    auto *headerActions = new QHBoxLayout;
    headerActions->setSpacing(8);
    for (auto *button : {&exchangeButton_, &settingsButton_}) {
        button->setProperty("iconOnly", true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedSize(36, 36);
        button->setIconSize(QSize(20, 20));
        headerActions->addWidget(button);
    }
    exchangeButton_.setIcon(QIcon(":/assets/exchange.png"));
    exchangeButton_.setCheckable(true);
    exchangeButton_.hide();
    settingsButton_.setIcon(QIcon(":/assets/settings.png"));
    connect(&settingsButton_, &QPushButton::clicked, this, &AssistantView::openSettings);
    header->addLayout(headerActions, 0, 1);
    header->setAlignment(headerActions, Qt::AlignRight | Qt::AlignVCenter);
    layout->addLayout(header);

    content_.addWidget(mascot_);
    layout->addWidget(&content_, 1);
    connect(&exchangeButton_, &QPushButton::toggled, this, [this](bool show) {
        if (show && !exchangeText_) {
            exchangeText_ = new QPlainTextEdit;
            exchangeText_->setObjectName("exchange");
            exchangeText_->setReadOnly(true);
            exchangeText_->setMinimumHeight(contentMinimumHeight);
            exchangeText_->setTabChangesFocus(true);
            exchangeText_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            content_.addWidget(exchangeText_);
        }
        content_.setCurrentWidget(show ? static_cast<QWidget *>(exchangeText_) : mascot_);
        updateExchange();
    });

    auto *card = new QFrame(this);
    card_ = card;
    card->setObjectName("statusCard");
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(cardPadding, cardPadding, cardPadding, cardPadding);
    cardLayout->setSpacing(cardSpacing);

    auto *status = new QGridLayout;
    status->setHorizontalSpacing(12);
    status->setVerticalSpacing(statusSpacing);
    status->setColumnStretch(1, 1);
    indicator_.setFixedSize(8, 8);
    title_.setObjectName("statusTitle");
    title_.setWordWrap(true);
    detail_.setObjectName("detail");
    detail_.setTextFormat(Qt::PlainText);
    detail_.setWordWrap(true);
    detail_.setTextInteractionFlags(Qt::TextSelectableByMouse);
    status->addWidget(&indicator_, 0, 0, Qt::AlignVCenter);
    status->addWidget(&title_, 0, 1);
    status->addWidget(&detail_, 1, 1);
    generationRate_.setObjectName("generationRate");
    status->addWidget(&generationRate_, 2, 1);
    cardLayout->addLayout(status);
    cardLayout->addStretch();

    auto *actions = new QVBoxLayout(&actions_);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(cardSpacing);
    auto *divider = new QFrame(&actions_);
    divider->setObjectName("divider");
    divider->setFixedHeight(1);
    actions->addWidget(divider);
    cardLayout->addWidget(&actions_);

    auto *shortcut = new QHBoxLayout(&shortcut_);
    shortcut->setContentsMargins(0, 0, 0, 0);
    shortcut->setSpacing(6);
    shortcutLabel_.setObjectName("shortcutLabel");
    shortcut->addWidget(&shortcutLabel_);
    shortcut->addStretch();
    auto *ctrl = new QLabel("Ctrl", &shortcut_);
    auto *plus = new QLabel("+", &shortcut_);
    auto *tab = new QLabel("Tab", &shortcut_);
    ctrl->setProperty("key", true);
    tab->setProperty("key", true);
    plus->setObjectName("shortcutLabel");
    shortcut->addWidget(ctrl);
    shortcut->addWidget(plus);
    shortcut->addWidget(tab);
    actions->addWidget(&shortcut_);

    auto *transfer = new QHBoxLayout(&transfer_);
    transfer->setContentsMargins(0, 0, 0, 0);
    transfer->setSpacing(12);
    progress_.setObjectName("progress");
    progress_.setFixedHeight(8);
    progress_.setTextVisible(false);
    percent_.setObjectName("percent");
    percent_.setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    percent_.setMinimumWidth(54);
    transfer->addWidget(&progress_, 1);
    transfer->addWidget(&percent_);
    actions->addWidget(&transfer_);

    for (auto *button : {&download_, &restart_, &talk_}) {
        button->setProperty("primary", true);
    }
    for (auto *button : {&download_, &cancelDownload_, &restart_, &talk_, &cancel_}) {
        button->setCursor(Qt::PointingHandCursor);
    }
    actions->addWidget(&download_);
    actions->addWidget(&cancelDownload_);
    actions->addWidget(&restart_);
    auto *controls = new QHBoxLayout(&controls_);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(8);
    controls->addWidget(&cancel_, 1);
    controls->addWidget(&talk_, 1);
    actions->addWidget(&controls_);
    auto *cancelShortcut = new QShortcut(Qt::Key_Escape, this);
    connect(cancelShortcut, &QShortcut::activated, this, [this] {
        if (cancel_.isVisible()) {
            cancel_.click();
        } else if (cancelDownload_.isVisible()) {
            cancelDownload_.click();
        }
    });
    layout->addWidget(card);
    updateLanguage();
}

void AssistantView::openSettings()
{
    QDialog dialog(this);
    dialog.setObjectName("settingsDialog");
    dialog.setMinimumWidth(370);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(12);

    auto *title = new QLabel;
    title->setObjectName("settingsTitle");
    layout->addWidget(title);
    auto *languageLabel = new QLabel;
    languageLabel->setObjectName("fieldLabel");
    layout->addWidget(languageLabel);
    auto *languages = new QHBoxLayout;
    languages->setSpacing(16);
    QButtonGroup choices(&dialog);
    auto *french = new QRadioButton("Français");
    auto *english = new QRadioButton("English");
    choices.addButton(french, 0);
    choices.addButton(english, 1);
    languages->addWidget(french);
    languages->addWidget(english);
    languages->addStretch();
    layout->addLayout(languages);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto *cancel = new QPushButton(&dialog);
    auto *save = new QPushButton(&dialog);
    save->setObjectName("saveSettings");
    save->setDefault(true);
    cancel->setAutoDefault(false);
    for (auto *button : {cancel, save}) {
        button->setCursor(Qt::PointingHandCursor);
    }
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(save);
    connect(save, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    layout->addSpacing(4);
    layout->addLayout(buttons);

    const std::array<Language, 2> languagesById{Language::French, Language::English};
    int current = language_ == Language::English ? 1 : 0;
    const auto render = [&] {
        const auto language = languagesById[current];
        title->setText(localized(language, "Paramètres", "Settings"));
        dialog.setWindowTitle(title->text());
        languageLabel->setText(localized(language, "Langue", "Language"));
        cancel->setText(localized(language, "Annuler", "Cancel"));
        save->setText(localized(language, "Enregistrer", "Save"));
    };
    choices.button(current)->setChecked(true);
    connect(&choices, &QButtonGroup::idClicked, &dialog, [&](int id) {
        current = id;
        render();
    });
    render();
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    language_ = languagesById[current];
    settings_.setValue("language", languageCode(language_));
    settings_.sync();
    updateLanguage();
    if (preferencesChanged) {
        preferencesChanged();
    }
}

void AssistantView::updateLanguage()
{
    subtitle_.setText(localized(language_, "Assistant vocal local", "Local voice assistant"));
    const auto settingsLabel = localized(language_, "Paramètres", "Settings");
    settingsButton_.setToolTip(settingsLabel);
    settingsButton_.setAccessibleName(settingsLabel);
    mascot_->setAccessibleName(localized(language_, "Mascotte de T.A.R.S.", "T.A.R.S. mascot"));
    progress_.setAccessibleName(localized(language_, "Progression du téléchargement", "Download progress"));
    updateExchange();
    showStatus(status_, statusDetail_, engineAvailable_);
    setTokensPerSecond(tokensPerSecond_);
}

void AssistantView::setShortcutAvailable(bool available)
{
    shortcutAvailable_ = available;
    showStatus(status_, statusDetail_, engineAvailable_);
}

void AssistantView::setExchange(const QString &question, const QString &answer)
{
    question_ = question;
    answer_ = answer;
    exchangeDirty_ = true;
    exchangeButton_.show();
    updateExchange();
}

void AssistantView::updateExchange()
{
    const auto copy = [this](const char *fr, const char *en) { return localized(language_, fr, en); };
    const auto exchangeLabel = exchangeButton_.isChecked() ? copy("Voir la mascotte", "Show mascot")
                                                           : copy("Voir le dernier échange", "Show last exchange");
    exchangeButton_.setToolTip(exchangeLabel);
    exchangeButton_.setAccessibleName(exchangeLabel);
    if (exchangeText_ && (exchangeDirty_ || exchangeLanguage_ != language_)) {
        exchangeDirty_ = false;
        exchangeLanguage_ = language_;
        exchangeText_->setAccessibleName(copy("Dernier échange", "Last exchange"));
        exchangeText_->clear();
        QTextCursor cursor(exchangeText_->document());
        QTextCharFormat heading;
        heading.setFontWeight(QFont::DemiBold);
        heading.setForeground(QColor("#9de3ff"));
        cursor.insertText(copy("Question", "Question"), heading);
        cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
        cursor.insertText(question_);
        cursor.insertBlock();
        cursor.insertBlock(QTextBlockFormat(), heading);
        cursor.insertText(copy("Réponse", "Answer"));
        cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
        cursor.insertText(answer_);
        cursor.movePosition(QTextCursor::Start);
        exchangeText_->setTextCursor(cursor);
    }
}

void AssistantView::setDownloadProgress(int percent)
{
    progress_.setValue(percent);
    percent_.setText(QString::number(percent) + " %");
}

void AssistantView::setTokensPerSecond(double rate)
{
    tokensPerSecond_ = rate;
    const bool english = language_ == Language::English;
    const QLocale locale(english ? QLocale::English : QLocale::French);
    generationRate_.setText(rate > 0
        ? localized(language_, "Génération du texte · %1 tokens/s", "Text generation · %1 tokens/s")
              .arg(locale.toString(rate, 'f', 1))
        : QString());
    generationRate_.setVisible(rate > 0);
}

void AssistantView::showStatus(Status status, const QString &detail, bool engineAvailable)
{
    status_ = status;
    statusDetail_ = detail;
    engineAvailable_ = engineAvailable;
    const auto copy = [this](const char *fr, const char *en) { return localized(language_, fr, en); };
    QString title;
    QString description = detail;
    QColor accent("#91ddff");
    bool showShortcut = false;
    switch (status) {
    case STATUS_SETUP:
        title = copy("Installer le modèle vocal", "Install the voice model");
        description = copy("Téléchargez LFM3-Omni-2B (1,39 Go) pour parler à T.A.R.S.",
                           "Download LFM3-Omni-2B (1.39 GB) to talk to T.A.R.S.");
        break;
    case STATUS_DOWNLOADING:
        title = copy("Téléchargement du modèle", "Downloading the model");
        description = "LFM3-Omni-2B";
        break;
    case STATUS_DOWNLOAD_FAILED:
        title = copy("Téléchargement interrompu", "Download interrupted");
        accent = QColor("#ffaaa2");
        break;
    case STATUS_LOADING:
        title = copy("Chargement du modèle", "Loading the model");
        description = copy("T.A.R.S. démarre LFM3-Omni-2B.", "T.A.R.S. is starting LFM3-Omni-2B.");
        break;
    case STATUS_READY:
        title = copy("Prêt à vous écouter", "Ready to listen");
        if (!shortcutAvailable_) {
            description = copy("Le raccourci Ctrl+Tab est indisponible dans cette session.",
                               "The Ctrl+Tab shortcut is unavailable in this session.");
        }
        accent = QColor("#82e9ca");
        showShortcut = true;
        break;
    case STATUS_LISTENING:
        title = copy("Micro ouvert", "Microphone on");
        description = copy("L’enregistrement dure jusqu’à 30 secondes.",
                           "Recordings last up to 30 seconds.");
        accent = QColor("#ffba8d");
        showShortcut = true;
        break;
    case STATUS_TRANSCRIBING:
        title = copy("Transcription en cours", "Transcribing");
        break;
    case STATUS_ANSWERING:
        title = copy("Réponse en préparation", "Preparing a response");
        break;
    case STATUS_SYNTHESIZING:
        title = copy("Voix en préparation", "Preparing the audio");
        break;
    case STATUS_SPEAKING:
        title = copy("Lecture de la réponse", "Speaking");
        accent = QColor("#c4b1ff");
        break;
    case STATUS_ERROR:
        title = copy("Un problème est survenu", "Something went wrong");
        accent = QColor("#ffaaa2");
        showShortcut = engineAvailable;
        break;
    }

    title_.setText(title);
    detail_.setText(description);
    detail_.setVisible(!description.isEmpty());
    indicator_.setStyleSheet(QString("background: %1; border-radius: 4px;").arg(accent.name()));
    mascot_->setAccent(accent);

    const bool canDownload = status == STATUS_SETUP || status == STATUS_DOWNLOAD_FAILED;
    const bool downloading = status == STATUS_DOWNLOADING;
    shortcutLabel_.setText(status == STATUS_LISTENING ? copy("Relâcher pour envoyer", "Release to send")
                                                      : copy("Maintenir pour parler", "Hold to speak"));
    shortcut_.setVisible(showShortcut && shortcutAvailable_);
    download_.setText(status == STATUS_DOWNLOAD_FAILED ? copy("Réessayer le téléchargement", "Retry download")
                                                      : copy("Télécharger le modèle", "Download the model"));
    download_.setVisible(canDownload);
    transfer_.setVisible(downloading);
    cancelDownload_.setText(copy("Annuler le téléchargement", "Cancel download"));
    cancelDownload_.setVisible(downloading);

    const bool canRestart = status == STATUS_ERROR && !engineAvailable;
    restart_.setText(copy("Redémarrer le moteur", "Restart engine"));
    restart_.setVisible(canRestart);

    const bool canTalk = status == STATUS_READY || status == STATUS_LISTENING ||
        (status == STATUS_ERROR && engineAvailable);
    const bool canCancel = status == STATUS_LISTENING || status == STATUS_TRANSCRIBING ||
        status == STATUS_ANSWERING || status == STATUS_SYNTHESIZING || status == STATUS_SPEAKING;
    talk_.setText(status == STATUS_LISTENING ? copy("Envoyer", "Send") : copy("Parler", "Speak"));
    cancel_.setText(copy("Annuler", "Cancel"));
    talk_.setVisible(canTalk);
    cancel_.setVisible(canCancel);
    controls_.setVisible(canTalk || canCancel);
    actions_.setVisible(canDownload || downloading || canRestart || canTalk || canCancel);

    // Keep the illustration and action row steady through a normal conversation.
    const int rowHeight = std::max(talk_.sizeHint().height(), cancel_.sizeHint().height());
    const int messageHeight = title_.fontMetrics().height() + detail_.fontMetrics().height() + 2 * statusSpacing;
    const int shortcutHeight = shortcutAvailable_ ? shortcut_.sizeHint().height() + cardSpacing : 0;
    card_->setMinimumHeight(2 * cardPadding + messageHeight + 2 * cardSpacing + 1 + shortcutHeight + rowHeight);
}
