#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace divisi::midi
{
/** One note, in ticks relative to the start of the file. */
struct Note
{
    int start = 0;
    int length = 0;
    int pitch = 60;
    int velocity = 90;
    int channel = 1;
};

/** One controller change (CC1 modulation, CC11 expression, anything else). */
struct Controller
{
    int ticks = 0;
    int controller = 1;
    int value = 0;
    int channel = 1;
};

struct TrackData
{
    juce::String name;
    juce::String instrument;
    std::vector<Note> notes;
    std::vector<Controller> controllers;
};

struct File
{
    int ticksPerQuarter = 480;
    double tempo = 120.0;
    std::vector<TrackData> tracks;
};

/** Reads a Standard MIDI File, format 0 or 1. Never throws; fills error on failure. */
bool readFile (const juce::File&, File&, juce::String& error);

/** Writes a format 1 Standard MIDI File: one conductor track, then one track per TrackData. */
bool writeFile (const juce::File&, const File&, juce::String& error);

juce::var toVar (const File&);
bool fromVar (const juce::var&, File&, juce::String& error);
}
