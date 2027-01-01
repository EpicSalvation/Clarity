// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SettingsManager.h"
#include "Core/Version.h"
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QDebug>
#include <QFile>

namespace Clarity {

namespace {

// What the setters accept. The getters check it again: a damaged settings file,
// or one of a later version, can contain anything.
const QStringList TRANSITION_TYPES = {"cut", "fade", "slideLeft", "slideRight", "slideUp", "slideDown"};
const QStringList LANGUAGES = {"system", "en", "es", "de", "fr"};
const QStringList THEME_MODES = {"system", "light", "dark"};
const QStringList REFERENCE_POSITIONS = {"top", "bottom"};

int readInt(const QSettings* settings, const QString& key, int fallback, int min, int max)
{
    bool ok = false;
    const int value = settings->value(key, fallback).toInt(&ok);
    return ok && value >= min && value <= max ? value : fallback;
}

QString readChoice(const QSettings* settings, const QString& key, const QString& fallback,
                   const QStringList& allowed)
{
    const QString value = settings->value(key, fallback).toString();
    return allowed.contains(value) ? value : fallback;
}

QString readColor(const QSettings* settings, const QString& key, const QString& fallback)
{
    const QString value = settings->value(key, fallback).toString();
    return QColor::isValidColorName(value) ? value : fallback;
}

} // namespace

SettingsManager::SettingsManager(QObject* parent)
    : QObject(parent)
    , m_settings(new QSettings(QCoreApplication::organizationName(),
                               QCoreApplication::applicationName(),
                               this))
{
    // Once: the confidence monitor creates one of these each time it reads a setting
    static bool logged = false;
    if (!logged)
        qDebug() << "SettingsManager: Settings file:" << m_settings->fileName();
    logged = true;
}

SettingsManager::~SettingsManager()
{
    // QSettings is a child object, will be deleted automatically
}

int SettingsManager::outputScreenIndex() const
{
    return readInt(m_settings, "Display/OutputScreenIndex", DEFAULT_OUTPUT_SCREEN_INDEX, -1, INT_MAX);
}

void SettingsManager::setOutputScreenIndex(int index)
{
    if (index < -1) {
        qWarning() << "SettingsManager: Invalid screen index:" << index;
        return;
    }

    int currentIndex = outputScreenIndex();
    if (currentIndex != index) {
        m_settings->setValue("Display/OutputScreenIndex", index);
        m_settings->sync(); // Ensure written to disk immediately
        emit outputScreenIndexChanged(index);
        qDebug() << "SettingsManager: Output screen index set to" << index;
    }
}

int SettingsManager::confidenceScreenIndex() const
{
    return readInt(m_settings, "Display/ConfidenceScreenIndex", DEFAULT_CONFIDENCE_SCREEN_INDEX, -1, INT_MAX);
}

void SettingsManager::setConfidenceScreenIndex(int index)
{
    if (index < -1) {
        qWarning() << "SettingsManager: Invalid screen index:" << index;
        return;
    }

    int currentIndex = confidenceScreenIndex();
    if (currentIndex != index) {
        m_settings->setValue("Display/ConfidenceScreenIndex", index);
        m_settings->sync(); // Ensure written to disk immediately
        emit confidenceScreenIndexChanged(index);
        qDebug() << "SettingsManager: Confidence screen index set to" << index;
    }
}

QString SettingsManager::confidenceFontFamily() const
{
    const QString family = m_settings->value("ConfidenceMonitor/FontFamily").toString();
    return family.isEmpty() ? "Arial" : family;
}

void SettingsManager::setConfidenceFontFamily(const QString& fontFamily)
{
    if (confidenceFontFamily() != fontFamily) {
        m_settings->setValue("ConfidenceMonitor/FontFamily", fontFamily);
        m_settings->sync();
        emit confidenceDisplaySettingsChanged();
        qDebug() << "SettingsManager: Confidence font family set to" << fontFamily;
    }
}

int SettingsManager::confidenceFontSize() const
{
    return readInt(m_settings, "ConfidenceMonitor/FontSize", DEFAULT_CONFIDENCE_FONT_SIZE, 8, 200);
}

void SettingsManager::setConfidenceFontSize(int size)
{
    if (size < 8 || size > 200) {
        qWarning() << "SettingsManager: Invalid font size:" << size;
        return;
    }

    if (confidenceFontSize() != size) {
        m_settings->setValue("ConfidenceMonitor/FontSize", size);
        m_settings->sync();
        emit confidenceDisplaySettingsChanged();
        qDebug() << "SettingsManager: Confidence font size set to" << size;
    }
}

QColor SettingsManager::confidenceTextColor() const
{
    return QColor(readColor(m_settings, "ConfidenceMonitor/TextColor", "#ffffff"));
}

void SettingsManager::setConfidenceTextColor(const QColor& color)
{
    if (color.isValid() && confidenceTextColor() != color) {
        m_settings->setValue("ConfidenceMonitor/TextColor", color.name());
        m_settings->sync();
        emit confidenceDisplaySettingsChanged();
        qDebug() << "SettingsManager: Confidence text color set to" << color.name();
    }
}

QColor SettingsManager::confidenceBackgroundColor() const
{
    return QColor(readColor(m_settings, "ConfidenceMonitor/BackgroundColor", "#2a2a2a"));
}

void SettingsManager::setConfidenceBackgroundColor(const QColor& color)
{
    if (color.isValid() && confidenceBackgroundColor() != color) {
        m_settings->setValue("ConfidenceMonitor/BackgroundColor", color.name());
        m_settings->sync();
        emit confidenceDisplaySettingsChanged();
        qDebug() << "SettingsManager: Confidence background color set to" << color.name();
    }
}

QString SettingsManager::transitionType() const
{
    return readChoice(m_settings, "Transitions/Type", "fade", TRANSITION_TYPES);
}

void SettingsManager::setTransitionType(const QString& type)
{
    if (!TRANSITION_TYPES.contains(type)) {
        qWarning() << "SettingsManager: Invalid transition type:" << type;
        return;
    }

    if (transitionType() != type) {
        m_settings->setValue("Transitions/Type", type);
        m_settings->sync();
        emit transitionSettingsChanged();
        qDebug() << "SettingsManager: Transition type set to" << type;
    }
}

int SettingsManager::transitionDuration() const
{
    return readInt(m_settings, "Transitions/Duration", DEFAULT_TRANSITION_DURATION, 0, 2000);
}

void SettingsManager::setTransitionDuration(int ms)
{
    if (ms < 0 || ms > 2000) {
        qWarning() << "SettingsManager: Invalid transition duration:" << ms;
        return;
    }

    if (transitionDuration() != ms) {
        m_settings->setValue("Transitions/Duration", ms);
        m_settings->sync();
        emit transitionSettingsChanged();
        qDebug() << "SettingsManager: Transition duration set to" << ms << "ms";
    }
}

bool SettingsManager::scrollWheelChangesInputs() const
{
    // Default is false - require click/focus before scroll wheel changes values
    return m_settings->value("UI/ScrollWheelChangesInputs", false).toBool();
}

void SettingsManager::setScrollWheelChangesInputs(bool enabled)
{
    if (scrollWheelChangesInputs() != enabled) {
        m_settings->setValue("UI/ScrollWheelChangesInputs", enabled);
        m_settings->sync();
        qDebug() << "SettingsManager: Scroll wheel changes inputs set to" << enabled;
    }
}

bool SettingsManager::remoteControlEnabled() const
{
    return m_settings->value("RemoteControl/Enabled", true).toBool();
}

void SettingsManager::setRemoteControlEnabled(bool enabled)
{
    if (remoteControlEnabled() != enabled) {
        m_settings->setValue("RemoteControl/Enabled", enabled);
        m_settings->sync();
        emit remoteControlSettingsChanged();
        qDebug() << "SettingsManager: Remote control enabled set to" << enabled;
    }
}

quint16 SettingsManager::remoteControlPort() const
{
    return static_cast<quint16>(readInt(m_settings, "RemoteControl/Port", DEFAULT_REMOTE_CONTROL_PORT, 1024, 65534));
}

void SettingsManager::setRemoteControlPort(quint16 port)
{
    if (port < 1024 || port > 65534) {
        qWarning() << "SettingsManager: Invalid port number:" << port;
        return;
    }

    if (remoteControlPort() != port) {
        m_settings->setValue("RemoteControl/Port", port);
        m_settings->sync();
        emit remoteControlSettingsChanged();
        qDebug() << "SettingsManager: Remote control port set to" << port;
    }
}

bool SettingsManager::remoteControlPinEnabled() const
{
    // Required unless turned off on purpose: the remote runs by default, and
    // church Wi-Fi is often open to everyone. Versions before this one only
    // stored the setting when it was changed, so this protects them too.
    return m_settings->value("RemoteControl/PinEnabled", true).toBool();
}

void SettingsManager::setRemoteControlPinEnabled(bool enabled)
{
    if (remoteControlPinEnabled() != enabled) {
        m_settings->setValue("RemoteControl/PinEnabled", enabled);
        m_settings->sync();
        emit remoteControlSettingsChanged();
        qDebug() << "SettingsManager: Remote control PIN enabled set to" << enabled;
    }
}

QString SettingsManager::remoteControlPin() const
{
    // Never empty: without a PIN, "PIN required" would lock everyone out or let
    // everyone in. A random one is made up the first time it is needed.
    QString pin = m_settings->value("RemoteControl/Pin").toString();
    static const QRegularExpression usable("^[0-9]{4,8}$");
    if (!usable.match(pin).hasMatch()) {
        pin = QString("%1").arg(QRandomGenerator::system()->bounded(1000000), 6, 10, QChar('0'));
        m_settings->setValue("RemoteControl/Pin", pin);
        m_settings->sync();
        qDebug() << "SettingsManager: Generated a remote control PIN";
    }
    return pin;
}

void SettingsManager::setRemoteControlPin(const QString& pin)
{
    // Allow 4-8 digit PINs only
    if (!pin.isEmpty() && (pin.length() < 4 || pin.length() > 8)) {
        qWarning() << "SettingsManager: PIN must be 4-8 digits";
        return;
    }

    // Validate that PIN contains only digits
    for (const QChar& c : pin) {
        if (!c.isDigit()) {
            qWarning() << "SettingsManager: PIN must contain only digits";
            return;
        }
    }

    if (remoteControlPin() != pin) {
        m_settings->setValue("RemoteControl/Pin", pin);
        m_settings->sync();
        emit remoteControlSettingsChanged();
        qDebug() << "SettingsManager: Remote control PIN updated";
    }
}

bool SettingsManager::showAllSlidesInGrid() const
{
    // Default is false - show only the selected item's slides
    return m_settings->value("UI/ShowAllSlidesInGrid", false).toBool();
}

void SettingsManager::setShowAllSlidesInGrid(bool showAll)
{
    if (showAllSlidesInGrid() != showAll) {
        m_settings->setValue("UI/ShowAllSlidesInGrid", showAll);
        m_settings->sync();
        emit slideGridModeChanged(showAll);
        qDebug() << "SettingsManager: Show all slides in grid set to" << showAll;
    }
}

int SettingsManager::playlistWidth() const
{
    return readInt(m_settings, "UI/PlaylistWidth", DEFAULT_PLAYLIST_WIDTH, MIN_PLAYLIST_WIDTH, MAX_PLAYLIST_WIDTH);
}

void SettingsManager::setPlaylistWidth(int width)
{
    width = qBound(MIN_PLAYLIST_WIDTH, width, MAX_PLAYLIST_WIDTH);
    if (playlistWidth() != width) {
        m_settings->setValue("UI/PlaylistWidth", width);
        m_settings->sync();
    }
}

int SettingsManager::slidePreviewWidth() const
{
    // Older versions had three sizes to choose from
    const QString old = m_settings->value("UI/SlidePreviewSize").toString();
    const int fallback = old == "small" ? 160 : old == "medium" ? 320 : old == "large" ? 640
                                                                           : DEFAULT_PREVIEW_WIDTH;
    return readInt(m_settings, "UI/SlidePreviewWidth", fallback, MIN_PREVIEW_WIDTH, MAX_PREVIEW_WIDTH);
}

void SettingsManager::setSlidePreviewWidth(int width)
{
    width = qBound(MIN_PREVIEW_WIDTH, width, MAX_PREVIEW_WIDTH);
    if (slidePreviewWidth() != width) {
        m_settings->setValue("UI/SlidePreviewWidth", width);
        m_settings->sync();
        emit slidePreviewWidthChanged(width);
    }
}

QString SettingsManager::language() const
{
    return readChoice(m_settings, "General/Language", "system", LANGUAGES);
}

void SettingsManager::setLanguage(const QString& languageCode)
{
    if (!LANGUAGES.contains(languageCode)) {
        qWarning() << "SettingsManager: Invalid language code:" << languageCode;
        return;
    }

    if (language() != languageCode) {
        m_settings->setValue("General/Language", languageCode);
        m_settings->sync();
        emit languageChanged(languageCode);
        qDebug() << "SettingsManager: Language set to" << languageCode;
    }
}

QString SettingsManager::preferredBibleTranslation() const
{
    return m_settings->value("Bible/PreferredTranslation", "KJV").toString();
}

void SettingsManager::setPreferredBibleTranslation(const QString& translationCode)
{
    if (preferredBibleTranslation() != translationCode) {
        m_settings->setValue("Bible/PreferredTranslation", translationCode);
        m_settings->sync();
    }
}

bool SettingsManager::rememberLastBibleTranslation() const
{
    return m_settings->value("Bible/RememberLastTranslation", true).toBool();
}

void SettingsManager::setRememberLastBibleTranslation(bool remember)
{
    if (rememberLastBibleTranslation() != remember) {
        m_settings->setValue("Bible/RememberLastTranslation", remember);
        m_settings->sync();
    }
}

QString SettingsManager::lastBibleTranslation() const
{
    return m_settings->value("Bible/LastTranslation", "KJV").toString();
}

void SettingsManager::setLastBibleTranslation(const QString& translationCode)
{
    if (lastBibleTranslation() != translationCode) {
        m_settings->setValue("Bible/LastTranslation", translationCode);
        m_settings->sync();
    }
}

QString SettingsManager::effectiveBibleTranslation() const
{
    if (rememberLastBibleTranslation()) {
        return lastBibleTranslation();
    }
    return preferredBibleTranslation();
}

bool SettingsManager::scriptureOneVersePerSlide() const
{
    return m_settings->value("Bible/OneVersePerSlide", false).toBool();
}

void SettingsManager::setScriptureOneVersePerSlide(bool onePerSlide)
{
    if (scriptureOneVersePerSlide() != onePerSlide) {
        m_settings->setValue("Bible/OneVersePerSlide", onePerSlide);
        m_settings->sync();
    }
}

QString SettingsManager::scriptureReferencePosition() const
{
    return readChoice(m_settings, "Bible/ScriptureReferencePosition", "top", REFERENCE_POSITIONS);
}

void SettingsManager::setScriptureReferencePosition(const QString& position)
{
    if (!REFERENCE_POSITIONS.contains(position)) {
        qWarning() << "SettingsManager: Invalid scripture reference position:" << position;
        return;
    }

    if (scriptureReferencePosition() != position) {
        m_settings->setValue("Bible/ScriptureReferencePosition", position);
        m_settings->sync();
    }
}

bool SettingsManager::redLettersEnabled() const
{
    return m_settings->value("Bible/RedLettersEnabled", true).toBool();
}

void SettingsManager::setRedLettersEnabled(bool enabled)
{
    if (redLettersEnabled() != enabled) {
        m_settings->setValue("Bible/RedLettersEnabled", enabled);
        m_settings->sync();
    }
}

QString SettingsManager::redLetterColor() const
{
    return readColor(m_settings, "Bible/RedLetterColor", "#cc0000");
}

void SettingsManager::setRedLetterColor(const QString& color)
{
    // Validate color string
    if (!QColor::isValidColorName(color)) {
        qWarning() << "SettingsManager: Invalid red letter color:" << color;
        return;
    }

    if (redLetterColor() != color) {
        m_settings->setValue("Bible/RedLetterColor", color);
        m_settings->sync();
    }
}

bool SettingsManager::usageTrackingEnabled() const
{
    return m_settings->value("CCLI/UsageTrackingEnabled", true).toBool();
}

void SettingsManager::setUsageTrackingEnabled(bool enabled)
{
    if (usageTrackingEnabled() != enabled) {
        m_settings->setValue("CCLI/UsageTrackingEnabled", enabled);
        m_settings->sync();
        qDebug() << "SettingsManager: Usage tracking enabled set to" << enabled;
    }
}

bool SettingsManager::promptForEventName() const
{
    return m_settings->value("CCLI/PromptForEventName", false).toBool();
}

void SettingsManager::setPromptForEventName(bool prompt)
{
    if (promptForEventName() != prompt) {
        m_settings->setValue("CCLI/PromptForEventName", prompt);
        m_settings->sync();
        qDebug() << "SettingsManager: Prompt for event name set to" << prompt;
    }
}

QString SettingsManager::defaultEventName() const
{
    return m_settings->value("CCLI/DefaultEventName", "Sunday Service").toString();
}

void SettingsManager::setDefaultEventName(const QString& name)
{
    if (defaultEventName() != name) {
        m_settings->setValue("CCLI/DefaultEventName", name);
        m_settings->sync();
        qDebug() << "SettingsManager: Default event name set to" << name;
    }
}

bool SettingsManager::showCcliOnTitleSlides() const
{
    return m_settings->value("Copyright/ShowCcliOnTitleSlides", false).toBool();
}

void SettingsManager::setShowCcliOnTitleSlides(bool enabled)
{
    if (showCcliOnTitleSlides() != enabled) {
        m_settings->setValue("Copyright/ShowCcliOnTitleSlides", enabled);
        m_settings->sync();
    }
}

QString SettingsManager::ccliLicenseNumber() const
{
    return m_settings->value("Copyright/CcliLicenseNumber", "").toString();
}

void SettingsManager::setCcliLicenseNumber(const QString& number)
{
    if (ccliLicenseNumber() != number) {
        m_settings->setValue("Copyright/CcliLicenseNumber", number);
        m_settings->sync();
    }
}

bool SettingsManager::showCopyrightSlide() const
{
    return m_settings->value("Copyright/ShowCopyrightSlide", false).toBool();
}

void SettingsManager::setShowCopyrightSlide(bool enabled)
{
    if (showCopyrightSlide() != enabled) {
        m_settings->setValue("Copyright/ShowCopyrightSlide", enabled);
        m_settings->sync();
    }
}

bool SettingsManager::cascadingBackgrounds() const
{
    return m_settings->value("Presentation/CascadingBackgrounds", true).toBool();
}

void SettingsManager::setCascadingBackgrounds(bool enabled)
{
    if (cascadingBackgrounds() != enabled) {
        m_settings->setValue("Presentation/CascadingBackgrounds", enabled);
        m_settings->sync();
    }
}

bool SettingsManager::scriptureThemeOverride() const
{
    return m_settings->value("Presentation/ScriptureThemeOverride", false).toBool();
}

void SettingsManager::setScriptureThemeOverride(bool enabled)
{
    if (scriptureThemeOverride() != enabled) {
        m_settings->setValue("Presentation/ScriptureThemeOverride", enabled);
        m_settings->sync();
    }
}

QString SettingsManager::scriptureThemeOverrideName() const
{
    return m_settings->value("Presentation/ScriptureThemeOverrideName", "").toString();
}

void SettingsManager::setScriptureThemeOverrideName(const QString& name)
{
    if (scriptureThemeOverrideName() != name) {
        m_settings->setValue("Presentation/ScriptureThemeOverrideName", name);
        m_settings->sync();
    }
}

bool SettingsManager::autoSyncLibraryGroups() const
{
    return m_settings->value("Library/AutoSyncGroups", false).toBool();
}

void SettingsManager::setAutoSyncLibraryGroups(bool enabled)
{
    if (autoSyncLibraryGroups() != enabled) {
        m_settings->setValue("Library/AutoSyncGroups", enabled);
        m_settings->sync();
    }
}

QString SettingsManager::esvApiKey() const
{
    return m_settings->value("ESV/ApiKey", "").toString();
}

void SettingsManager::setEsvApiKey(const QString& key)
{
    if (esvApiKey() != key) {
        m_settings->setValue("ESV/ApiKey", key);
        m_settings->sync();
        emit esvApiKeyChanged();
        qDebug() << "SettingsManager: ESV API key updated";
    }
}

bool SettingsManager::hasEsvApiKey() const
{
    return !esvApiKey().trimmed().isEmpty();
}

int SettingsManager::esvCachedVerseCount() const
{
    return m_settings->value("ESV/CachedVerseCount", 0).toInt();
}

void SettingsManager::setEsvCachedVerseCount(int count)
{
    m_settings->setValue("ESV/CachedVerseCount", qMax(0, count));
    m_settings->sync();
}

QString SettingsManager::apiBibleApiKey() const
{
    return m_settings->value("ApiBible/ApiKey", "").toString();
}

void SettingsManager::setApiBibleApiKey(const QString& key)
{
    if (apiBibleApiKey() != key) {
        m_settings->setValue("ApiBible/ApiKey", key);
        m_settings->sync();
        emit apiBibleApiKeyChanged();
        qDebug() << "SettingsManager: API.bible API key updated";
    }
}

bool SettingsManager::hasApiBibleApiKey() const
{
    return !apiBibleApiKey().trimmed().isEmpty();
}

QString SettingsManager::apiBibleLastBibleId() const
{
    return m_settings->value("ApiBible/LastBibleId", "").toString();
}

void SettingsManager::setApiBibleLastBibleId(const QString& bibleId)
{
    if (apiBibleLastBibleId() != bibleId) {
        m_settings->setValue("ApiBible/LastBibleId", bibleId);
        m_settings->sync();
    }
}

QString SettingsManager::apiBibleLastLanguage() const
{
    return m_settings->value("ApiBible/LastLanguage", "eng").toString();
}

void SettingsManager::setApiBibleLastLanguage(const QString& languageCode)
{
    if (apiBibleLastLanguage() != languageCode) {
        m_settings->setValue("ApiBible/LastLanguage", languageCode);
        m_settings->sync();
    }
}

QStringList SettingsManager::recentFiles() const
{
    QStringList files = m_settings->value("RecentFiles/List").toStringList();
    // Prune files that no longer exist
    QStringList existing;
    for (const QString& f : files) {
        if (QFile::exists(f)) {
            existing.append(f);
        }
    }
    return existing;
}

void SettingsManager::addRecentFile(const QString& path)
{
    QStringList files = m_settings->value("RecentFiles/List").toStringList();
    files.removeAll(path);
    files.prepend(path);
    while (files.size() > 10) {
        files.removeLast();
    }
    m_settings->setValue("RecentFiles/List", files);
    m_settings->sync();
    emit recentFilesChanged();
}

void SettingsManager::removeRecentFile(const QString& path)
{
    QStringList files = m_settings->value("RecentFiles/List").toStringList();
    if (files.removeAll(path) > 0) {
        m_settings->setValue("RecentFiles/List", files);
        m_settings->sync();
        emit recentFilesChanged();
    }
}

void SettingsManager::clearRecentFiles()
{
    m_settings->remove("RecentFiles/List");
    m_settings->sync();
    emit recentFilesChanged();
}

void SettingsManager::resetToDefaults()
{
    qDebug() << "SettingsManager: Resetting all settings to defaults";
    m_settings->clear();
    emit outputScreenIndexChanged(DEFAULT_OUTPUT_SCREEN_INDEX);
    emit confidenceScreenIndexChanged(DEFAULT_CONFIDENCE_SCREEN_INDEX);
    emit confidenceDisplaySettingsChanged();
    emit transitionSettingsChanged();
    emit remoteControlSettingsChanged();
    emit languageChanged("system");
    emit slidePreviewWidthChanged(DEFAULT_PREVIEW_WIDTH);
}

SongFormat SettingsManager::songFormat() const
{
    SongFormat format;
    format.fontFamily = m_settings->value("Songs/FontFamily").toString();
    format.fontSize = readInt(m_settings, "Songs/FontSize", format.fontSize,
                              SongFormat::MIN_FONT_SIZE, SongFormat::MAX_FONT_SIZE);
    format.maxLines = readInt(m_settings, "Songs/MaxLines", format.maxLines, 0, SongFormat::MAX_LINES);
    format.sectionLabels = m_settings->value("Songs/SectionLabels", format.sectionLabels).toBool();
    format.titleSlide = m_settings->value("Songs/TitleSlide", format.titleSlide).toBool();
    return format;
}

void SettingsManager::setSongFormat(const SongFormat& format)
{
    if (format == songFormat())
        return;
    m_settings->setValue("Songs/FontFamily", format.fontFamily);
    m_settings->setValue("Songs/FontSize", format.fontSize);
    m_settings->setValue("Songs/MaxLines", format.maxLines);
    m_settings->setValue("Songs/SectionLabels", format.sectionLabels);
    m_settings->setValue("Songs/TitleSlide", format.titleSlide);
    m_settings->sync();
}

QString SettingsManager::themeMode() const
{
    return readChoice(m_settings, "UI/ThemeMode", "system", THEME_MODES);
}

void SettingsManager::setThemeMode(const QString& mode)
{
    if (themeMode() != mode) {
        m_settings->setValue("UI/ThemeMode", mode);
        m_settings->sync();
        emit themeModeChanged(mode);
    }
}

bool SettingsManager::hasCompletedMainTour() const
{
    return m_settings->value("Tour/MainCompleted", false).toBool();
}

void SettingsManager::setHasCompletedMainTour(bool completed)
{
    m_settings->setValue("Tour/MainCompleted", completed);
    m_settings->sync();
}

bool SettingsManager::hasCompletedSettingsTour() const
{
    return m_settings->value("Tour/SettingsCompleted", false).toBool();
}

void SettingsManager::setHasCompletedSettingsTour(bool completed)
{
    m_settings->setValue("Tour/SettingsCompleted", completed);
    m_settings->sync();
}

bool SettingsManager::autoCheckForUpdates() const
{
    return m_settings->value("Updates/AutoCheckEnabled", true).toBool();
}

void SettingsManager::setAutoCheckForUpdates(bool enabled)
{
    if (autoCheckForUpdates() != enabled) {
        m_settings->setValue("Updates/AutoCheckEnabled", enabled);
        m_settings->sync();
    }
}

bool SettingsManager::includeBetaUpdates() const
{
    // Someone running a beta wants to hear about the next one. With "off" as the
    // default they were told that Clarity is up to date, whatever came out.
    const bool runningBeta = QString(CLARITY_VERSION_SUFFIX).startsWith('-');
    return m_settings->value("Updates/IncludeBeta", runningBeta).toBool();
}

void SettingsManager::setIncludeBetaUpdates(bool enabled)
{
    if (includeBetaUpdates() != enabled) {
        m_settings->setValue("Updates/IncludeBeta", enabled);
        m_settings->sync();
    }
}

QString SettingsManager::lastUpdateCheck() const
{
    return m_settings->value("Updates/LastChecked", "").toString();
}

void SettingsManager::setLastUpdateCheck(const QString& isoDate)
{
    m_settings->setValue("Updates/LastChecked", isoDate);
    m_settings->sync();
}

} // namespace Clarity
