// The moving pictures of the lessons, drawn between y 24 and 94.
#pragma once
#include "gfx.h"

enum class Scene {
    Places, Waves, Ruler, Spectrum, Strength, Reach, Antenna, Modulation, Chain,
    Multiplex, Rds, Capture,
    Simplex, Repeater, Pair, Tone, Squelch, Channels, Spelling, Trunk, Finder, Narrow, Which, Nxdn, Dpmr, Past,
    Slots, Colour, Group, RadioId, Idle, Vocoder, Buzz, Frames, Lock, DmrData, Linked,
    TetraWork, TetraSlots, TetraCell, TetraCalls, TetraTurns, TetraVoice, TetraEcho, TetraLock, TetraScreen, TetraRoam,
    Sky, Handoff, BothHeard, Spacing, Acars,
    Bits, Check, Aprs, Balloon, Sensor, Pager, Ship, Weather, Tyre, Landing, Picture, Satellite, Closed,
    MorseShape, MorseTime, MorseLearn, MorseCall,
    AppPlan, AppLabels, AppScan, AppAlerts, AppFollow, AppDeep
};

// t: seconds since the step was opened.
void draw_scene(Canvas& c, Scene s, int variant, float t);
