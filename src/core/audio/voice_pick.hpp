#pragma once

// **Which voice a new effect takes** when a console has a fixed number of them:
// a free one if there is one, else the one furthest through its sample, which is
// the one whose end is missed least. Round robin cut off whatever was oldest by
// call, so a long sound lost its tail to a burst of footsteps while voices that
// had already finished sat idle.

namespace mc::audio {

struct VoiceUse {
    bool playing = false;
    float progress = 0.0f;  // 0..1 through its sample
};

// The index into `voices`, or -1 when there are none.
int pickVoice(const VoiceUse* voices, int count);

}  // namespace mc::audio
