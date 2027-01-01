#include "shared/locales/motorsport.h"

/* Native MasterBank mixer groups. Identity is read through the bus description getID interface. */
static const Channel channels[FM5_AUDIO_COUNT] = {
    {"EoAudioMusic", UI_volume_music},
    {"EoAudioVoice", UI_volume_voiceover},
    {"EoAudioCar", UI_volume_car},
    {"EoAudioTyres", UI_volume_tyres},
    {"EoAudioCollisions", UI_volume_collision},
    {"EoAudioCockpit", UI_volume_cockpit_sounds},
    {"EoAudioTrack", UI_volume_track_ambience},
    {"EoAudioCrowd", UI_volume_crowd},
    {"EoAudioGarage", UI_volume_garage_ambience},
    {"EoAudioObjects", UI_volume_world_objects},
    {"EoAudioReverb", UI_volume_environment_reverb},
    {"EoAudioWind", UI_volume_wind},
    {"EoAudioInterface", UI_volume_interface_sounds},
    {"EoAudioVista", UI_volume_forzavista_effects},
};

/* Use sibling buses where a parent mixes two slider categories. FMOD
   already applies the parent gain to every child, including at mute. */
static const struct {
    unsigned slider;
    uint64_t guid[2];
} routes[] = {
    {0, {0x402b72beb934cbe9ULL, 0x2adb8ac20b6fccadULL}}, /* bus:/master/mastersubgroup/m_music */
    {1, {0x4f8b4c6b175e3b97ULL, 0x8b3f857f61774e86ULL}}, /* bus:/master/mastersubgroup/m_vo */
    {2, {0x4319480beada52b7ULL, 0xbfaba417d0f916aaULL}}, /* bus:/master/mastersubgroup/m_car */
    {2,
     {0x4e94c15b2aadafa0ULL,
      0xb2590b23dc06d38dULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/m_lfe_car */
    {2,
     {0x4eb4b137513a9d10ULL,
      0xff949fe3b4af2cbaULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/lfe_carsource */
    {3, {0x436905844eb10e34ULL, 0xddbe1f5c39e2149dULL}}, /* bus:/master/mastersubgroup/m_tires */
    {4, {0x43efa79b529c79acULL, 0xc8a9b85c3fda62abULL}}, /* bus:/master/mastersubgroup/m_collisions */
    {4,
     {0x4145436cf8d3afeeULL,
      0x9f244073a0af05a5ULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/m_lfe_collision */
    {5, {0x43251c7650f95fc1ULL, 0x585f4619d0cfada3ULL}}, /* bus:/master/mastersubgroup/m_cockpit */
    {6,
     {0x456c47d6b2951c7cULL,
      0x3cfd9ee34778908eULL}}, /* bus:/master/mastersubgroup/m_tracks/m_track_os/track_os */
    {6,
     {0x4af8d110c62a2b79ULL,
      0xf4bc8b42cda1dea8ULL}}, /* bus:/master/mastersubgroup/m_tracks/m_crowds/track_misc */
    {6, {0x4894cec52dc10ac1ULL, 0x3ddd0ea8ec8a268aULL}}, /* bus:/master/mastersubgroup/m_tracks/helicopter */
    {6,
     {0x4bb6c9a7774bd15fULL,
      0x6cc8362419269da0ULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/m_lfe_track */
    {6,
     {0x40985ce662b46f5bULL,
      0xdfdbe5c1019b2dbdULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/m_lfe_trackos */
    {7,
     {0x4ab04d7c281e6f00ULL,
      0xf6e2be0544c773abULL}}, /* bus:/master/mastersubgroup/m_tracks/m_crowds/crwd_sm */
    {7,
     {0x417359e34ac34ea5ULL,
      0xa728430655e224abULL}}, /* bus:/master/mastersubgroup/m_tracks/m_crowds/crwd_md */
    {7,
     {0x4a22a4f62b96c338ULL,
      0x103f672785e60ca8ULL}}, /* bus:/master/mastersubgroup/m_tracks/m_crowds/crwd_lg */
    {7, {0x4e44a6ac0936e6d6ULL, 0xe8b49f7c320240bdULL}}, /* bus:/master/mastersubgroup/m_tracks/m_crowdbys */
    {7,
     {0x43e708be78f813b4ULL,
      0xa60814a4853fac9cULL}}, /* bus:/master/mastersubgroup/m_tracks/m_track_os/crwd_os */
    {8, {0x45e62b0cf753113dULL, 0xf9c81b9bff81a682ULL}}, /* bus:/master/mastersubgroup/m_homespaceamb */
    {9, {0x453c52c93a848d53ULL, 0xfb0298fe3dc43887ULL}}, /* bus:/master/mastersubgroup/m_sos */
    {9,
     {0x40500b7427422befULL,
      0x8d225a1296804b9cULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/m_lfe_sos */
    {10, {0x40afe7d1c5045a8aULL, 0x4dbb9f1933c9b394ULL}}, /* bus:/master/mastersubgroup/m_environment */
    {11, {0x477e9eac9b93ae12ULL, 0xa132a3a4421bf7aeULL}}, /* bus:/master/mastersubgroup/m_wind */
    {12, {0x484f6117510bff96ULL, 0xf71e7b12b341ffadULL}}, /* bus:/master/m_ui/ui */
    {12,
     {0x4e220da30d7bf8e8ULL, 0x775e0e1b1444e597ULL}}, /* bus:/master/mastersubgroup/lfe_master/lfe/m_lfe_ui */
    {13, {0x4a33651bf32a4dfaULL, 0xde20e78dfbb52696ULL}}, /* bus:/master/mastersubgroup/m_autovista */
    {13, {0x4e7c533ce4228ba7ULL, 0x5c922abc4269e681ULL}}, /* bus:/master/m_ui/fv */
};
