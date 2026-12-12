// The choice of a voice for a new effect. See voice_pick.hpp.

#include "core/audio/voice_pick.hpp"

namespace mc::audio {

int pickVoice(const VoiceUse* voices, int count)
{
    int chosen = -1;
    for (int i = 0; i < count; ++i) {
        if (!voices[i].playing) {
            return i;
        }
        if (chosen < 0 || voices[i].progress > voices[chosen].progress) {
            chosen = i;
        }
    }
    return chosen;
}

}  // namespace mc::audio
