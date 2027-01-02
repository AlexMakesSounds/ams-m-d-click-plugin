#pragma once
#include <juce_data_structures/juce_data_structures.h>

// Window preferences shared by every AMS M-D-Click on this computer: the window size the user chose last
// (new instances open at it) and the light / dark look. Each plugin instance also keeps its own size in the session.
//   Mac: ~/Library/Application Support/AMS/AMS M-D-Click.settings     Windows: the AMS folder in %APPDATA%
// Used from the message thread only.
class UiSettings
{
public:
    static constexpr float kDefaultScale = 0.75f;

    UiSettings()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "AMS M-D-Click";
        o.filenameSuffix = ".settings";
        o.folderName = "AMS";
        o.osxLibrarySubFolder = "Application Support";
        o.millisecondsBeforeSaving = -1;          // saved explicitly
        file = std::make_unique<juce::PropertiesFile> (o);
    }

    void reload()              { file->reload(); }                       // another DAW may have changed it
    float getScale() const     { return (float) file->getDoubleValue ("scale", (double) kDefaultScale); }
    void setScale (float s)    { file->setValue ("scale", (double) s); }
    bool isLight() const       { return file->getBoolValue ("light", false); }
    void setLight (bool l)     { file->setValue ("light", l); save(); }
    void save()                { file->saveIfNeeded(); }

private:
    std::unique_ptr<juce::PropertiesFile> file;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSettings)
};
