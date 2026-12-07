#include "interface.h"

#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QLineEdit>
#include <QPainter>
#include <QRadioButton>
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
    QPushButton, QLineEdit {
        background: #172131; color: #eef4fc; border: 1px solid #354660;
        border-radius: 8px; padding: 8px 12px; font-size: 13px;
    }
    QPushButton:hover { background: #203047; }
    QPushButton:focus, QLineEdit:focus { border-color: #9de3ff; }
    QLineEdit { padding: 10px; selection-background-color: #2c5e7d; }
    QRadioButton { spacing: 8px; padding: 4px; }
    QRadioButton::indicator {
        width: 12px; height: 12px; border: 1px solid #7c93ad;
        border-radius: 7px; background: #172131;
    }
    QRadioButton::indicator:checked { background: #9de3ff; border: 2px solid #4d758f; }
    QPushButton#download, QPushButton#saveSettings {
        background: #9de3ff; color: #0b2433; border-color: #9de3ff; font-weight: 700;
    }
    QPushButton#download:hover, QPushButton#saveSettings:hover { background: #c0efff; }
    QPushButton#download:focus, QPushButton#saveSettings:focus { border-color: #ffffff; }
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
        accent_ = accent;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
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

private:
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
    layout->addWidget(mascot_, 1);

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

    download_.setObjectName("download");
    download_.setCursor(Qt::PointingHandCursor);
    actions->addWidget(&download_);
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
    showStatus(status_, statusDetail_, canRetryWithShortcut_);
}

void AssistantView::setDownloadProgress(int percent)
{
    progress_.setValue(percent);
    percent_.setText(QString::number(percent) + " %");
}

void AssistantView::showStatus(Status status, const QString &detail, bool canRetryWithShortcut)
{
    status_ = status;
    statusDetail_ = detail;
    canRetryWithShortcut_ = canRetryWithShortcut;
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
        description = copy("Relâchez le raccourci pour envoyer votre question.",
                           "Release the shortcut to send your question.");
        accent = QColor("#82e9ca");
        showShortcut = true;
        break;
    case Status::Listening:
        title = copy("Micro ouvert", "Microphone on");
        accent = QColor("#ffba8d");
        showShortcut = true;
        break;
    case Status::Transcribing:
        title = copy("Transcription en cours", "Transcribing");
        break;
    case Status::Answering:
        title = copy("Réponse en préparation", "Preparing a response");
        break;
    case Status::Speaking:
        title = copy("Lecture de la réponse", "Speaking");
        accent = QColor("#c4b1ff");
        break;
    case Status::Error:
        title = copy("T.A.R.S. a rencontré un problème", "T.A.R.S. ran into a problem");
        accent = QColor("#ffaaa2");
        showShortcut = canRetryWithShortcut;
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
    shortcut_.setVisible(showShortcut);
    download_.setText(status == Status::DownloadFailed ? copy("Réessayer le téléchargement", "Retry download")
                                                      : copy("Télécharger le modèle", "Download the model"));
    download_.setVisible(canDownload);
    transfer_.setVisible(downloading);
    actions_.setVisible(showShortcut || canDownload || downloading);
}
