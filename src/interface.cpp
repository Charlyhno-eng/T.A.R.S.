#include "interface.h"

#include <QPlainTextEdit>

#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QLineEdit>
#include <QPainter>
#include <QRadioButton>
#include <QShortcut>
#include <QTextCursor>
#include <QVBoxLayout>

#include <array>

namespace {
constexpr auto interfaceStyle = R"(
    QWidget#assistant, QDialog#settingsDialog { background: #0c111a; color: #eef4fc; }
    QDialog#settingsDialog { border: 1px solid #354660; }
    QLabel#brand { color: #f3f7ff; font-size: 34px; font-weight: 700; }
    QLabel#subtitle, QLabel#settingsHint { color: #abb9ca; font-size: 13px; }
    QWidget#mascot {
        background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #141e2e, stop:1 #0e1622);
        border: 1px solid #253448; border-radius: 22px;
    }
    QFrame#statusCard { background: #151e2b; border: 1px solid #2a394d; border-radius: 18px; }
    QLabel#statusTitle, QLabel#settingsTitle { color: #f3f7ff; font-size: 20px; font-weight: 700; }
    QLabel#detail, QLabel#shortcutLabel, QLabel#percent { color: #b7c8db; font-size: 13px; }
    QLabel#fieldLabel, QRadioButton { color: #edf4ff; font-size: 14px; }
    QLabel#fieldLabel { font-weight: 600; }
    QFrame#divider { background: #2a394d; }
    QLabel[key="true"] {
        background: #202c3d; color: #e2effd; border: 1px solid #3b506b;
        border-radius: 6px; padding: 3px 9px; font-size: 13px; font-weight: 600;
    }
    QPushButton, QLineEdit, QPlainTextEdit {
        background: #172131; color: #eef4fc; border: 1px solid #354660;
        border-radius: 8px; padding: 8px 12px; font-size: 13px;
    }
    QPushButton:hover { background: #203047; }
    QPushButton:focus, QLineEdit:focus, QPlainTextEdit:focus { border-color: #9de3ff; }
    QLineEdit { padding: 10px; selection-background-color: #2c5e7d; }
    QRadioButton { spacing: 8px; padding: 4px; }
    QRadioButton::indicator {
        width: 12px; height: 12px; border: 1px solid #7c93ad;
        border-radius: 7px; background: #172131;
    }
    QRadioButton::indicator:checked { background: #9de3ff; border: 2px solid #4d758f; }
    QPushButton[primary="true"], QPushButton#saveSettings {
        background: #9de3ff; color: #0b2433; border-color: #9de3ff; font-weight: 700;
    }
    QPushButton[primary="true"]:hover, QPushButton#saveSettings:hover { background: #c0efff; }
    QPushButton[primary="true"]:focus, QPushButton#saveSettings:focus { border-color: #ffffff; }
    QProgressBar#progress { background: #263a52; border: none; border-radius: 4px; }
    QProgressBar#progress::chunk { background: #9de3ff; border-radius: 4px; }
)";

QString phraseKey(Language language)
{
    return QString("waitingPhrase/") + languageCode(language);
}
}

class Mascot : public QWidget {
public:
    explicit Mascot(QWidget *parent) : QWidget(parent)
    {
        setObjectName("mascot");
        setAttribute(Qt::WA_StyledBackground);
        setMinimumHeight(190);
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
        painter.translate(rect().center() + QPoint(1, 1));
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
    layout->setContentsMargins(24, 21, 24, 24);
    layout->setSpacing(16);

    auto *header = new QHBoxLayout;
    auto *identity = new QVBoxLayout;
    identity->setSpacing(0);
    auto *brand = new QLabel("T.A.R.S.", this);
    brand->setObjectName("brand");
    subtitle_.setObjectName("subtitle");
    identity->addWidget(brand);
    identity->addWidget(&subtitle_);
    header->addLayout(identity, 1);
    settingsButton_.setCursor(Qt::PointingHandCursor);
    connect(&settingsButton_, &QPushButton::clicked, this, &AssistantView::openSettings);
    header->addWidget(&settingsButton_, 0, Qt::AlignVCenter);
    layout->addLayout(header);
    content_.addWidget(mascot_);
    layout->addWidget(&content_, 1);
    exchangeButton_.setCursor(Qt::PointingHandCursor);
    exchangeButton_.setCheckable(true);
    exchangeButton_.hide();
    connect(&exchangeButton_, &QPushButton::toggled, this, [this](bool show) {
        if (show && !exchangeText_) {
            exchangeText_ = new QPlainTextEdit;
            exchangeText_->setReadOnly(true);
            exchangeText_->setMinimumHeight(190);
            content_.addWidget(exchangeText_);
        }
        content_.setCurrentWidget(show ? static_cast<QWidget *>(exchangeText_) : mascot_);
        updateExchange();
    });
    layout->addWidget(&exchangeButton_, 0, Qt::AlignRight);

    auto *card = new QFrame(this);
    card->setObjectName("statusCard");
    card->setMinimumHeight(134);
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(18, 15, 18, 15);
    cardLayout->setSpacing(13);
    cardLayout->setAlignment(Qt::AlignVCenter);

    auto *status = new QHBoxLayout;
    status->setSpacing(12);
    indicator_.setFixedSize(9, 9);
    title_.setObjectName("statusTitle");
    title_.setWordWrap(true);
    detail_.setObjectName("detail");
    detail_.setTextFormat(Qt::PlainText);
    detail_.setWordWrap(true);
    detail_.setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *message = new QVBoxLayout;
    message->setSpacing(4);
    message->addWidget(&title_);
    message->addWidget(&detail_);
    auto *marker = new QVBoxLayout;
    marker->addSpacing(8);
    marker->addWidget(&indicator_);
    marker->addStretch();
    status->addLayout(marker);
    status->addLayout(message, 1);
    cardLayout->addLayout(status);

    auto *actions = new QVBoxLayout(&actions_);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(12);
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
    transfer->setContentsMargins(0, 2, 0, 2);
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
    controls->addWidget(&talk_, 1);
    controls->addWidget(&cancel_, 1);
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

QString AssistantView::waitingPhrase(Language language) const
{
    const auto phrase = settings_.value(phraseKey(language)).toString().trimmed();
    return phrase.isEmpty() ? defaultWaitingPhrase(language) : phrase;
}

void AssistantView::openSettings()
{
    QDialog dialog(this);
    dialog.setObjectName("settingsDialog");
    dialog.setMinimumWidth(370);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 18, 22, 20);
    layout->setSpacing(12);

    auto *title = new QLabel;
    title->setObjectName("settingsTitle");
    layout->addWidget(title);
    auto *languageLabel = new QLabel;
    languageLabel->setObjectName("fieldLabel");
    layout->addWidget(languageLabel);
    auto *languages = new QHBoxLayout;
    QButtonGroup choices(&dialog);
    auto *french = new QRadioButton("Français");
    auto *english = new QRadioButton("English");
    choices.addButton(french, 0);
    choices.addButton(english, 1);
    languages->addWidget(french);
    languages->addWidget(english);
    languages->addStretch();
    layout->addLayout(languages);

    auto *phraseLabel = new QLabel;
    phraseLabel->setObjectName("fieldLabel");
    auto *phrase = new QLineEdit;
    phrase->setMaxLength(160);
    phraseLabel->setBuddy(phrase);
    auto *hint = new QLabel;
    hint->setObjectName("settingsHint");
    hint->setWordWrap(true);
    layout->addSpacing(2);
    layout->addWidget(phraseLabel);
    layout->addWidget(phrase);
    layout->addWidget(hint);

    auto *buttons = new QDialogButtonBox;
    auto *cancel = buttons->addButton(QString(), QDialogButtonBox::RejectRole);
    auto *save = buttons->addButton(QString(), QDialogButtonBox::AcceptRole);
    save->setObjectName("saveSettings");
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addSpacing(4);
    layout->addWidget(buttons);

    const std::array<Language, 2> languagesById{Language::French, Language::English};
    std::array<QString, 2> drafts{waitingPhrase(Language::French), waitingPhrase(Language::English)};
    int current = language_ == Language::English ? 1 : 0;
    const auto render = [&] {
        const auto language = languagesById[current];
        title->setText(localized(language, "Paramètres", "Settings"));
        dialog.setWindowTitle(title->text());
        languageLabel->setText(localized(language, "Langue", "Language"));
        phraseLabel->setText(localized(language, "Phrase d’attente", "Waiting phrase"));
        phrase->setText(drafts[current]);
        phrase->setPlaceholderText(defaultWaitingPhrase(language));
        hint->setText(localized(language,
            "Laissez le champ vide pour rétablir la phrase par défaut. Elle est aussi utilisée "
            "le temps de préparer la version audio de votre phrase.",
            "Leave the field blank to restore the default. It also plays while your custom audio is being prepared."));
        cancel->setText(localized(language, "Annuler", "Cancel"));
        save->setText(localized(language, "Enregistrer", "Save"));
    };
    choices.button(current)->setChecked(true);
    connect(&choices, &QButtonGroup::idClicked, &dialog, [&](int id) {
        drafts[current] = phrase->text();
        current = id;
        render();
    });
    render();
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    drafts[current] = phrase->text();
    language_ = languagesById[current];
    settings_.setValue("language", languageCode(language_));
    for (size_t i = 0; i < drafts.size(); ++i) {
        const auto value = drafts[i].trimmed();
        const auto key = phraseKey(languagesById[i]);
        if (value.isEmpty() || value == defaultWaitingPhrase(languagesById[i])) {
            settings_.remove(key);
        } else {
            settings_.setValue(key, value);
        }
    }
    settings_.sync();
    updateLanguage();
    if (preferencesChanged) {
        preferencesChanged();
    }
}

void AssistantView::updateLanguage()
{
    subtitle_.setText(localized(language_, "Assistant vocal local", "Local voice assistant"));
    settingsButton_.setText(localized(language_, "Paramètres", "Settings"));
    mascot_->setAccessibleName(localized(language_, "Mascotte de T.A.R.S.", "T.A.R.S. mascot"));
    progress_.setAccessibleName(localized(language_, "Progression du téléchargement", "Download progress"));
    updateExchange();
    showStatus(status_, statusDetail_, engineAvailable_);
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
    exchangeButton_.show();
    updateExchange();
}

void AssistantView::updateExchange()
{
    const auto copy = [this](const char *fr, const char *en) { return localized(language_, fr, en); };
    exchangeButton_.setText(exchangeButton_.isChecked() ? copy("Voir la mascotte", "Show mascot")
                                                       : copy("Voir le dernier échange", "Show last exchange"));
    if (exchangeText_ && !answer_.isEmpty()) {
        exchangeText_->setAccessibleName(copy("Dernier échange", "Last exchange"));
        const auto text = copy("Question", "Question") + "\n" + question_ + "\n\n" +
            copy("Réponse", "Answer") + "\n" + answer_;
        if (exchangeText_->toPlainText() != text) {
            exchangeText_->setPlainText(text);
        }
    }
}

void AssistantView::setDownloadProgress(int percent)
{
    progress_.setValue(percent);
    percent_.setText(QString::number(percent) + " %");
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
    case Status::Setup:
        title = copy("Installer le modèle vocal", "Install the voice model");
        description = copy("Téléchargez LFM3-Omni-2B (1,39 Go) pour parler à T.A.R.S.",
                           "Download LFM3-Omni-2B (1.39 GB) to talk to T.A.R.S.");
        break;
    case Status::Downloading:
        title = copy("Téléchargement du modèle", "Downloading the model");
        description = "LFM3-Omni-2B";
        break;
    case Status::DownloadFailed:
        title = copy("Téléchargement interrompu", "Download interrupted");
        accent = QColor("#ffaaa2");
        break;
    case Status::Loading:
        title = copy("Chargement du modèle", "Loading the model");
        description = copy("T.A.R.S. démarre LFM3-Omni-2B.", "T.A.R.S. is starting LFM3-Omni-2B.");
        break;
    case Status::Ready:
        title = copy("Prêt à vous écouter", "Ready to listen");
        if (!shortcutAvailable_) {
            description = copy("Le raccourci Ctrl+Tab est indisponible dans cette session.",
                               "The Ctrl+Tab shortcut is unavailable in this session.");
        }
        accent = QColor("#82e9ca");
        showShortcut = true;
        break;
    case Status::Listening:
        title = copy("Micro ouvert", "Microphone on");
        description = copy("L’enregistrement dure jusqu’à 30 secondes.",
                           "Recordings last up to 30 seconds.");
        accent = QColor("#ffba8d");
        showShortcut = true;
        break;
    case Status::Transcribing:
        title = copy("Transcription en cours", "Transcribing");
        break;
    case Status::Answering:
        title = copy("Réponse en préparation", "Preparing a response");
        break;
    case Status::Synthesizing:
        title = copy("Voix en préparation", "Preparing the audio");
        break;
    case Status::Speaking:
        title = copy("Lecture de la réponse", "Speaking");
        accent = QColor("#c4b1ff");
        break;
    case Status::Error:
        title = copy("T.A.R.S. a rencontré un problème", "T.A.R.S. ran into a problem");
        accent = QColor("#ffaaa2");
        showShortcut = engineAvailable;
        break;
    }

    title_.setText(title);
    detail_.setText(description);
    detail_.setVisible(!description.isEmpty());
    indicator_.setStyleSheet(QString("background: %1; border-radius: 4px;").arg(accent.name()));
    mascot_->setAccent(accent);

    const bool canDownload = status == Status::Setup || status == Status::DownloadFailed;
    const bool downloading = status == Status::Downloading;
    shortcutLabel_.setText(status == Status::Listening ? copy("Relâcher pour envoyer", "Release to send")
                                                      : copy("Maintenir pour parler", "Hold to speak"));
    shortcut_.setVisible(showShortcut && shortcutAvailable_);
    download_.setText(status == Status::DownloadFailed ? copy("Réessayer le téléchargement", "Retry download")
                                                      : copy("Télécharger le modèle", "Download the model"));
    download_.setVisible(canDownload);
    transfer_.setVisible(downloading);
    cancelDownload_.setText(copy("Annuler le téléchargement", "Cancel download"));
    cancelDownload_.setVisible(downloading);

    const bool canRestart = status == Status::Error && !engineAvailable;
    restart_.setText(copy("Redémarrer le moteur", "Restart engine"));
    restart_.setVisible(canRestart);

    const bool canTalk = status == Status::Ready || status == Status::Listening ||
        (status == Status::Error && engineAvailable);
    const bool canCancel = status == Status::Listening || status == Status::Transcribing ||
        status == Status::Answering || status == Status::Synthesizing || status == Status::Speaking;
    talk_.setText(status == Status::Listening ? copy("Envoyer", "Send") : copy("Parler", "Speak"));
    cancel_.setText(copy("Annuler", "Cancel"));
    talk_.setVisible(canTalk);
    cancel_.setVisible(canCancel);
    controls_.setVisible(canTalk || canCancel);
    actions_.setVisible(canDownload || downloading || canRestart || canTalk || canCancel);
}
