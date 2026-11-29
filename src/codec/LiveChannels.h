// The media-asset channel block of a scene (specs/render/live-inputs.md LI§3.3,
// §3.4): 0690 › 06B0 › 06B0 › 06E4 › 1000 › 1004 › 1009 records, 148 of them
// in the order Live (1100) ×32, Clip (1200) ×32, GFX (1800) ×32, Super
// (18FF) ×16, Image channel (18D0) ×32, Aux (18E0) ×4. Every kind shares the
// common fields (1101 index, 1102 target, 113A name, 110C priority, 113B
// active); the Live, Clip, GFX and Image channel records are decoded in full,
// the others stay opaque.
// Values are read by element id, never by position (older saves have fewer
// fields); missing fields read as the 5.3 defaults.
#pragma once

#include "ElementStream.h"

#include <QList>
#include <QString>
#include <QStringView>

#include <array>

namespace obc::codec {

// The channel kinds of 06E4 (LI§1.3), in file order.
enum class MediaKind : quint8 { Live, Clip, Gfx, Super, Image, Aux };
struct MediaKindInfo {
    MediaKind kind;
    quint16 record;   // 1100 …
    int count;        // 32, 32, 32, 16, 32, 4
    const char *id;   // the list id prefix: LIVE, CLIP, GFX, SUPERCHANNEL, IMAGECHANNEL, AUX
    const char *image; // BUILT_IN*IMAGE*<image><n>
};
const MediaKindInfo &mediaKindInfo(MediaKind k);
const MediaKindInfo *mediaKindOfRecord(quint16 recordId);

// The Live record's targets (LI§1.2): file 1102.
enum LiveTarget : quint32 { TargetInactive = 0, TargetDve = 1, TargetTexture = 2, TargetHybrid = 3 };

// The pictures of the Live, Clip, GFX and Image channels in one numbering (render::live, the
// texture's channel number): Live n → n, Clip n → 32 + n (clip-channels.md CL§1.4),
// GFX n → 64 + n (gfx-channels.md GFX§8.2: the GFX picture is engine-global like a Live one,
// user decision 2026-11-20), Image n → 96 + n (image-channels.md IC§4.1: that picture is per
// scene — the image of the scene's own record).
constexpr int ClipPictureBase = 32;
constexpr int GfxPictureBase = 64;
constexpr int ImagePictureBase = 96;
constexpr int MediaPictures = 128;
// An Image channel's default PRIORITY: its record's place among the 148 (IC§2 [V]: 113 … 144).
constexpr int ImageDefaultPriorityBase = 112;
int pictureOf(MediaKind kind, int channel); // 0 for other kinds or a channel outside 1 … 32
MediaKind pictureKind(int picture);         // Live, Clip, Gfx or Image
int pictureChannel(int picture);            // 1 … 32 within its kind

// The clip block of a Clip record (CL§3.2): 1201 … 120D.
constexpr double ClipUnsetLoopOut = 9223372036854775808.0; // 120B default 2^63 (unset)
constexpr double ClipUnboundedOut = 85899345.88;            // 1204 of a missing file / still image [V bytes]
struct ClipBlock {
    bool autorun = false;     // 1201
    QString name;             // 1202 [I]: the clip name as given
    double in = 0, out = 0;   // 1203, 1204 seconds
    quint8 flag1205 = 1;      // 1205 [?]
    bool upscaleLuma = false; // 1207
    double speed = 1;         // 1208
    quint8 u1209 = 0;         // 1209 [?]
    double loopIn = 0;        // 120A
    double loopOut = ClipUnsetLoopOut; // 120B
    quint32 loopCount = 0;    // 120C
    quint32 repeatMode = 0;   // 120D: 0 NONE, 1 FIELD, 2 FRAME
};
ClipBlock decodeClipBlock(const Element *record);

// Decoded values of one Live, Clip, GFX or Image channel record (LI§3.4, CL§3.2, GFX§3.2,
// IC§3) as the renderer needs them.
struct LiveChannelSettings {
    MediaKind kind = MediaKind::Live;
    int channel = 0;          // 1-based within its kind
    quint32 target = TargetInactive; // stored value (may be anything a file holds)
    bool active = true;       // 113B
    QString name;             // 113A
    qint32 priority = 0;      // 110C
    float posX = 0, posY = 0, sizeX = 100, sizeY = 100; // % of the output
    float centerX = 0, centerY = 0;                     // % of the DVE size
    std::array<float, 4> crop{0, 0, 0, 0};              // L R T B, % of the DVE size
    float alpha = 100;
    std::array<float, 2> contentPos{50, 50}, contentCenter{50, 50}, contentSize{100, 100};
    std::array<float, 4> contentCrop{0, 0, 0, 0};
    quint32 zoomMode = 1;                               // 0 ORIGINAL, 1 SCALE_TO_FILL, 2 FIT_MAX, 3 FIT_MIN
    std::array<float, 4> border{0, 0, 0, 1};            // rgb, alpha 0..1
    bool keepAspect = false;
    quint32 format = 0;                                 // 0 RGB, 1 RGBA
    ClipBlock clip;                                     // Clip records only
    // GFX records (gfx-channels.md GFX§2.3, §3.2).
    bool forceKey = false;                              // 1139
    bool controlledAnimation = false;                   // 1138
    quint32 colorBlend = 2, keyBlend = 2;               // keys 0x00010005 / 0x00010006 (GFX default PREMULTIPLIED_ALPHA)
    // Image channel records (image-channels.md IC§2, §3).
    QString image;                                      // 18D1: the IMAGE string verbatim; empty: no image
    const Element *animation = nullptr;                 // the record's stage list 0223 (CL§4.4), or null
    bool isDve() const { return target == TargetDve || target == TargetHybrid; }
    bool isTexture() const { return target == TargetTexture || target == TargetHybrid; }
    int picture() const { return pictureOf(kind, channel); }
};

// The 1004 list of 06E4 (null without one).
Element *mediaChannelList(Element *doc0690);
const Element *mediaChannelList(const Element *doc0690);
// The record element (1100 …) of channel `n` (1-based) of a kind, or null.
Element *mediaChannelRecord(Element *doc0690, MediaKind kind, int n);
const Element *mediaChannelRecord(const Element *doc0690, MediaKind kind, int n);

LiveChannelSettings decodeLiveRecord(const Element *record, int channel, MediaKind kind = MediaKind::Live);

// The GFX block of a GFX record (GFX§3.2): 1801 … 1808 and the keyed values 0x00000001 /
// 0x00030000. Missing fields read as the defaults.
struct GfxBlock {
    bool hasScene = false;          // 1801 present
    quint32 sceneRef = 0;           // its <0004 [i]>: index into the host's references (link list 2)
    qint32 camera = 0;              // 1804: −1 MAIN_SCENE, 0 AUTO, 1 … 16
    quint32 width = 0, height = 0;  // 1802 / 1803 (0 0: the output size, RESOLUTION_DEFAULT 1)
    bool lensDistortion = false;    // 1805
    bool cubeMap = false;           // 1806
    quint32 cubeResolution = 2048;  // 1807
    QString cubeFaces = QStringLiteral("ALL"); // 1808
    QString requestedFormat = QStringLiteral("default"); // key 0x00000001
    bool winmask = true;            // key 0x00030000
};
GfxBlock decodeGfxBlock(const Element *record);
// A GFX channel's image name: BUILT_IN*IMAGE*GFX<n>.
QString gfxImageName(int channel);
// The 32 Live channels (defaults where the block or a record is missing).
QList<LiveChannelSettings> decodeLiveChannels(const Element *doc0690);
// The 32 Live channels, the 32 Clip channels, the 32 GFX channels and the 32 Image channels:
// index picture − 1.
QList<LiveChannelSettings> decodeMediaChannels(const Element *doc0690);

// "BUILT_IN*IMAGE*LIVE7" → 7 (also "LIVE7"); 0 when not a Live channel name
// or the number is outside 1 … 32.
int liveChannelOfImageName(QStringView name);
QString liveImageName(int channel); // BUILT_IN*IMAGE*LIVE<n>
// "BUILT_IN*IMAGE*CLIP3" / "CLIP3" → 3 (CL§1.1), 0 otherwise.
int clipChannelOfImageName(QStringView name);
// A Live, Clip, GFX or Image channel name → its picture number (Live n, 32 + Clip n, 64 + GFX n,
// 96 + Image n), 0 otherwise.
int mediaPictureOfImageName(QStringView name);
// "BUILT_IN*IMAGE*IMAGECHANNEL3" / "IMAGECHANNEL3" → 3 (IC§1), 0 otherwise.
int imageChannelOfImageName(QStringView name);
QString mediaShortName(int picture); // LIVE<n> / CLIP<n> / GFX<n> / IMAGECHANNEL<n>
QString mediaImageName(int picture); // BUILT_IN*IMAGE*LIVE<n> / …CLIP<n> / …GFX<n> / …IMAGECHANNEL<n>

// The V4 material slot form of a media asset (LI§3.2): <0410 <0006 class 0x0126>
// <0770 <0007 [1] <0410 "LIVE2">>>>; the short name, or empty.
constexpr quint32 MediaAssetSlotClass = 0x0126;
QString mediaAssetSlotName(const Element *slotValue0410);

// --- scene video globals and image zones (ui/global-media-assets.md GMA§3.1) ---------------

// The header of the channel block (0690 › 06B0 › 06B0 › 06E4 › 1000) and the legacy copy
// 0690 › 06B0 › 06B0 › 06AD › 07E0 (07E1 … 07E3, the per-channel list 07E4).
Element *mediaHeader(Element *doc0690);
const Element *mediaHeader(const Element *doc0690);
Element *legacyVideoBlock(Element *doc0690);
const Element *legacyVideoBlock(const Element *doc0690);
// The 07E4 entry (0-based) of Live channel n (1 … 32) [V GMA§3.1 obc_gma_v3dve, I for the
// order]: the legacy list holds Live1, Live2, Clip1, Clip2, Live3 … Live32 (34 entries).
int legacyLiveEntry(int live);

// The graphics targets of 1001 / 1002: 0 INACTIVE, 1 DVE; any other stored value reads −1.
constexpr qint32 GraphicsInactive = 0, GraphicsDve = 1;
struct SceneVideoGlobals {
    qint32 backgroundTarget = GraphicsDve; // 1001 (+ 07E1)
    qint32 foregroundTarget = GraphicsDve; // 1002 (+ 07E2)
    qint32 foregroundPriority = 300;       // 1003 (+ 07E3)
    qint32 vbiChannel = 0;                 // 1005: channel number − 1
    QString vbiKind = QStringLiteral("LIVE"); // 100A: LIVE, CLIP or INVALID
    bool showDveChannels = true;           // 1007
    qint32 gfxOut = -1;                    // 1008: GFX number − 1, −1 INACTIVE
    bool backgroundGraphics() const { return backgroundTarget == GraphicsDve; }
    bool foregroundGraphics() const { return foregroundTarget == GraphicsDve; }
};
SceneVideoGlobals decodeSceneVideoGlobals(const Element *doc0690);

// The scene's image slots (texture objects 0770 in 0690 › <slot>): the image in 078B (a
// reference <0004 [i]> or a media asset <0778 "BUILT_IN*IMAGE*LIVE1">), the stereo mode in
// 078A, the Active flag a bit of 06B0 › 06B0 › 0691.
enum class ImageZone { Background, Foreground, Aux, Depth };
quint16 imageZoneSlot(ImageZone z); // 0697, 069A, 6606, 06FE
quint16 imageZoneBit(ImageZone z);  // 0x0040, 0x0020, 0x1000, 0x0800
struct SceneImageZone {
    bool active = false;
    quint32 stereoMode = 0;      // NONE CONFIG OVER_UNDER_LEFT_TOP OVER_UNDER_RIGHT_TOP SIDE_BY_SIDE_LEFT_FIRST SIDE_BY_SIDE_RIGHT_FIRST
    bool hasImage = false;       // 078B present
    bool hasRef = false;
    quint32 imageRef = 0;        // index into link list 2
    QString builtIn;             // BUILT_IN*IMAGE*… of a media asset
    int picture = 0;             // its Live / Clip picture (Live n, 32 + Clip n), 0 otherwise
    int gfx = 0;                 // its GFX channel (1 … 32), 0 otherwise
};
SceneImageZone decodeImageZone(const Element *doc0690, ImageZone z);
// "BUILT_IN*IMAGE*GFX3" / "GFX3" → 3, 0 otherwise.
int gfxChannelOfImageName(QStringView name);

// --- stage clip keys (CL§4) ---------------------------------------------------------------

constexpr quint32 ClipChannelClass = 30;        // 02A0 payload of the `Clip` channel
constexpr double ClipKeyUnsetLoopOut = 42949672.88; // 05F2 unset, and the length of an infinite key [V bytes]

// A key 05C9 (CL§4.4).
struct ClipKey {
    QString name;          // 05BF
    double time = 0;       // 05C6
    QString clip;          // 05CB as given
    double start = 0;      // 05CC
    double end = 3;        // 05CD
    double length = 3;     // 05CE
    quint32 u05CF = 3;     // 1 with a clip, 3 for an empty key [?]
    bool beforeBlack = false; // 05DD
    bool afterBlack = true;   // 05DE
    quint8 u05DF = 0;      // [?]
    double loopIn = 0;     // 05F1
    double loopOut = ClipKeyUnsetLoopOut; // 05F2
    qint32 loopCount = 0;  // 05F3 (−1 infinite)
    bool lock = false;     // 05F4
    bool loopOutSet() const { return loopOut < ClipKeyUnsetLoopOut * 0.5; }
    // LOOPIN / LOOPOUT as read (they follow START / END while unset, CL§4.2; the file
    // keeps LOOPIN = START while it was not set).
    double effectiveLoopIn() const { return loopIn; }
    double effectiveLoopOut() const { return loopOutSet() ? loopOut : end; }
    // A 3/4-point loop is defined (LOOPVALIDITY): loop points set and not the whole portion
    // (while they follow START / END the file holds LOOPIN = START, LOOPOUT = END once a clip is
    // set, CL§4.4 [V obc_cl_d key 2]).
    bool loopValid() const { return loopOutSet() && (loopIn != start || loopOut != end); }
    // The unrolled length: (END − START) + LOOPCOUNT × (LOOPOUT − LOOPIN) (CL§4.2), summed as
    // the engine does; infinite (−1): ClipKeyUnsetLoopOut.
    double naturalLength() const;
    // DURATION (CL§4.2): the locked length, else the natural one.
    double duration() const { return lock ? length : naturalLength(); }
};
ClipKey decodeClipKey(const Element *key05C9);
void writeClipKey(Element *key05C9, const ClipKey &k); // every field, in the file order (CL§4.4)
Element newClipKeyElement(const ClipKey &k);

struct ClipKeyChannel {
    QString director;      // 02C0
    QList<ClipKey> keys;
};
// The `Clip` channels (class 30) of a record's stage list.
QList<ClipKeyChannel> decodeClipKeyChannels(const Element *list0223);

// What a clip key channel shows at a channel-local time (CL§4.3, OBC rule [I]).
struct ClipKeyFrame {
    enum Kind { None, Black, Frame } kind = None; // None: no key at all
    int key = -1;          // the key whose clip is shown
    QString clip;
    double clipTime = 0;   // seconds into the clip
};
ClipKeyFrame clipKeyFrameAt(const QList<ClipKey> &keys, double t);
// The clip time of a key at local time u ∈ [0, duration) (the 3/4-point loop unrolled; a
// locked key longer than its portion plays the portion again).
double clipKeyClipTime(const ClipKey &k, double u);

// The engine's save of a key (CL§4.4 loop-count quirk [I]): the count it writes when the
// key's time is the f32 `time`, the output frame rate `fps`, the count `count`.
qint32 engineSavedLoopCount(const ClipKey &k, double fps);

} // namespace obc::codec
