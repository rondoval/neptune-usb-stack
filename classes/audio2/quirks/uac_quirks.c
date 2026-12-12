/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: quirk table and lookup
 *----------------------------------------------------------------------------
 * Pure. The rows are transcribed from docs/usbaudio2/device-behaviour.md,
 * by its section; they name devices, the design names only the bits
 * (design §13.1).
 *
 * Lookup is a chain (design §17.2, pattern 9): the device's own row, then its
 * vendor's; the first hit wins. A device row is therefore complete: rows of a
 * vendor with a rule of its own repeat that rule through its macro.
 */

#include <string.h>

#include "quirks/uac_quirks.h"
#include "common/cls_count.h"

#define ANY UACQ_ANY_PRODUCT

/* behaviour §8, §15: TEAC and Playback Design pause after every class
   request and after every SET_INTERFACE */
#define TEAC_PAUSES         .uqe_RequestPause = 20, .uqe_InterfacePause = 50
#define HEADSET_PAUSE       .uqe_InterfacePause = 50
/* behaviour §6, §15: the Behringer UMC family */
#define BEHRINGER_UMC       .uqe_Bits = UACQ_PARTNER_SEARCH | UACQ_PLAYBACK_FIRST
/* behaviour §15: Focusrite and Novation */
#define FOCUSRITE           UACQ_NO_SELECTOR_WRITE | UACQ_ALT_RATE_PAIRS
/* behaviour §5: Line 6 Helix family */
#define HELIX               .uqe_Bits = UACQ_RATE_48K_ONLY

/* behaviour §5: Presonus Studio 1810c, 1824c, 1824 list every rate on every
   alternate; a wrong pair hangs the device */
static const struct UacRateLimit PresonusRates[] =
{
    { .url_Min = 0, .url_Max = 48000, .url_Alternate = 1 },
    { .url_Min = 88200, .url_Max = 96000, .url_Alternate = 2 },
    { .url_Min = 176400, .url_Max = 0xffffffff, .url_Alternate = 3 },
    { .url_Min = 0, .url_Max = 0, .url_Alternate = 0 },
};

/* behaviour §11: mainboard audio reporting jacks from other IDs */
static const struct UacStatusRemap Trx40Remaps[] =
{
    { .usr_From = 10, .usr_To = 16 },
    { .usr_From = 11, .usr_To = 17 },
    { .usr_From = 13, .usr_To = 7 },
    { .usr_From = 14, .usr_To = 8 },
    { .usr_From = 15, .usr_To = 9 },
};

static const struct UacStatusRemap B450Remaps[] =
{
    { .usr_From = 13, .usr_To = 21 },
    { .usr_From = 14, .usr_To = 22 },
    { .usr_From = 19, .usr_To = 11 },
    { .usr_From = 20, .usr_To = 12 },
    { .usr_From = 17, .usr_To = 9 },
};

/* behaviour §10: control fixes. A fix for every entity applies to every
   control of its kind: the behaviour names the control ("speaker volume",
   "microphone volume") but not its unit. So a device listed for one
   direction gets the fix on the other direction's volume too; for the
   lowest-is-mute lists that changes only how its lowest step reads. */
#define EVERY_ENTITY   UAC_FIX_EVERY_ENTITY
#define EVERY_CHANNEL  UAC_FIX_EVERY_CHANNEL

/* a volume silent below a raw value: that value is its MIN */
#define MINIMUM_FIX(raw) \
    { .ucx_Fix = UACX_MINIMUM, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL, \
      .ucx_Min = (raw) }
/* every control of a unit left alone */
#define UNIT_ALONE(unit) \
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = (unit), .ucx_Kind = UACC_NONE, .ucx_Channel = EVERY_CHANNEL }
/* a unit's real purpose: the port map binds that level to its volume (behaviour §10, "control meanings") */
#define ROLE_FIX(unit, role) \
    { .ucx_Fix = UACX_ROLE, .ucx_Entity = (unit), .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL, \
      .ucx_Role = (role) }
/* a unit's volume spans so many 1/256 dB, up to 0 dB */
#define UNIT_DB_SCALE(unit, span) \
    { .ucx_Fix = UACX_DB_SCALE, .ucx_Entity = (unit), .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL, \
      .ucx_Res = (span) }

/* KEF X300A, Arcam rPAC: any access to feature unit 10 locks up the firmware */
static const struct UacControlFix FeatureUnit10Alone[] =
{
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 10, .ucx_Kind = UACC_NONE, .ucx_Channel = EVERY_CHANNEL },
};

/* Plantronics GameCom 780: feature unit 9's volume is broken; its master is
   set once to 0xE374 (about -28.5 dB) at bind, other values are too loud or
   silent */
static const struct UacControlFix GameComFixes[] =
{
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 9, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL },
    { .ucx_Fix = UACX_WRITE_AT_BIND, .ucx_Entity = 9, .ucx_Kind = UACC_VOLUME, .ucx_Channel = 0, .ucx_Value = -7308 },
};

/* mainboard audio on the ALC1220-VB: feature unit 19's input gain pad
   returns garbage */
static const struct UacControlFix Alc1220Fixes[] =
{
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 19, .ucx_Kind = UACC_INPUT_GAIN_PAD, .ucx_Channel = EVERY_CHANNEL },
};

/* Dell WD15 dock: extension unit 4 errors; feature units 16 and 19 break on
   zero volume, so they are left alone and their channels 1 and 2 set to raw
   0 (0 dB) at bind and after a resume */
static const struct UacControlFix DellWd15Fixes[] =
{
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 4, .ucx_Kind = UACC_NONE, .ucx_Channel = EVERY_CHANNEL },
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 16, .ucx_Kind = UACC_NONE, .ucx_Channel = EVERY_CHANNEL },
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 19, .ucx_Kind = UACC_NONE, .ucx_Channel = EVERY_CHANNEL },
    { .ucx_Fix = UACX_WRITE_AT_BIND, .ucx_Entity = 16, .ucx_Kind = UACC_VOLUME, .ucx_Channel = 1 },
    { .ucx_Fix = UACX_WRITE_AT_BIND, .ucx_Entity = 16, .ucx_Kind = UACC_VOLUME, .ucx_Channel = 2 },
    { .ucx_Fix = UACX_WRITE_AT_BIND, .ucx_Entity = 19, .ucx_Kind = UACC_VOLUME, .ucx_Channel = 1 },
    { .ucx_Fix = UACX_WRITE_AT_BIND, .ucx_Entity = 19, .ucx_Kind = UACC_VOLUME, .ucx_Channel = 2 },
};

/* QuickCam E3500's microphone volume */
static const struct UacControlFix QuickCamE3500Fixes[] =
{
    { .ucx_Fix = UACX_RANGE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL,
      .ucx_Min = 6080, .ucx_Max = 8768, .ucx_Res = 192 },
};

/* Logitech webcams: the microphone volume really steps by 384 (1.5 dB) */
static const struct UacControlFix Resolution384[] =
{
    { .ucx_Fix = UACX_RESOLUTION, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL,
      .ucx_Res = 384 },
};

/* HP 320 FHD, NexiGo N930AF: their microphone volume steps by 16 */
static const struct UacControlFix Resolution16[] =
{
    { .ucx_Fix = UACX_RESOLUTION, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL,
      .ucx_Res = 16 },
};

/* MOONDROP Quark2: anything below -14208 (-55.5 dB) is silent */
static const struct UacControlFix Quark2Fixes[] =
{
    { .ucx_Fix = UACX_MINIMUM, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL,
      .ucx_Min = -14208 },
};

/* the volume's lowest value is silence */
static const struct UacControlFix LowestIsMute[] =
{
    { .ucx_Fix = UACX_LOWEST_IS_MUTE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME,
      .ucx_Channel = EVERY_CHANNEL },
};

/* dB scale fixes: the raw range spans so many 1/256 dB, up to 0 dB */
#define DB_SCALE_FIX(span) \
    { .ucx_Fix = UACX_DB_SCALE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL, \
      .ucx_Res = (span) }
#define LOWEST_IS_MUTE_FIX \
    { .ucx_Fix = UACX_LOWEST_IS_MUTE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, \
      .ucx_Channel = EVERY_CHANNEL }

/* Bose Companion 5 counts in 1/16 dB: -50.06 to -0.06 dB, taken as 50 dB up
   to 0 dB */
static const struct UacControlFix BoseCompanion5Fixes[] = { DB_SCALE_FIX(50 * 256) };
/* Bose Revolve+: -82.83 to 0 dB, the lowest mutes */
static const struct UacControlFix BoseRevolveFixes[] = { DB_SCALE_FIX(21204), LOWEST_IS_MUTE_FIX };
/* Razer Barracuda X 2.4: -65.62 to 0 dB */
static const struct UacControlFix BarracudaFixes[] = { DB_SCALE_FIX(16799) };
/* Sennheiser PC 8: -95 to 0 dB */
static const struct UacControlFix SennheiserPc8Fixes[] = { DB_SCALE_FIX(95 * 256) };

/* MS USB Link: raw 2 to 129 is -32.25 to 0 dB, the lowest mutes */
static const struct UacControlFix MsUsbLinkFixes[] =
{
    { .ucx_Fix = UACX_RANGE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL,
      .ucx_Min = 2, .ucx_Max = 129, .ucx_Res = 1 },
    DB_SCALE_FIX(8256),
    LOWEST_IS_MUTE_FIX,
    UNIT_ALONE(10),     /* its feature unit 10 doesn't work */
};

/* linear volumes: the raw value is proportional to amplitude, MIN silent */
static const struct UacControlFix LinearVolume[] =
{
    { .ucx_Fix = UACX_LINEAR_VOLUME, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME,
      .ucx_Channel = EVERY_CHANNEL },
};

/* MS LifeChat LX-3000: the speaker volume steps by 192 (0.75 dB), and its lowest value mutes */
static const struct UacControlFix LifeChatFixes[] =
{
    { .ucx_Fix = UACX_RESOLUTION, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_VOLUME, .ucx_Channel = EVERY_CHANNEL,
      .ucx_Res = 192 },
    LOWEST_IS_MUTE_FIX,
};

/* C-Media CM102-A+: the PCM volume's real MIN is -256 */
static const struct UacControlFix Cm102Fixes[] = { MINIMUM_FIX(-256) };
/* PDP Riffmaster: silent below -2560 (-10 dB) */
static const struct UacControlFix RiffmasterFixes[] = { MINIMUM_FIX(-2560) };
/* MOONDROP JU Jiu: silent below -10880 (-42.5 dB) */
static const struct UacControlFix JuJiuFixes[] = { MINIMUM_FIX(-10880) };
/* Huawei CM-Q3 headset: silent below -11264 (-44 dB); the lowest value mutes, on playback and capture */
static const struct UacControlFix HuaweiHeadsetFixes[] = { MINIMUM_FIX(-11264), LOWEST_IS_MUTE_FIX };

/* GET_CUR answers a constant: the last value written is served instead */
static const struct UacControlFix ConstantCur[] =
{
    { .ucx_Fix = UACX_CONSTANT_CUR, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_NONE, .ucx_Channel = EVERY_CHANNEL },
};

/* LineX FM Transmitter: the master volume of feature unit 3 doesn't work */
static const struct UacControlFix LineXFixes[] =
{
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = 3, .ucx_Kind = UACC_VOLUME, .ucx_Channel = 0 },
};
/* SB0500: extension units without a known purpose */
static const struct UacControlFix Sb0500Fixes[] = { UNIT_ALONE(17), UNIT_ALONE(21), UNIT_ALONE(23), UNIT_ALONE(27) };
/* a USB adapter with optical and analogue out: it describes a microphone and capture controls it lacks */
static const struct UacControlFix OpticalAdapterFixes[] =
{
    UNIT_ALONE(3), UNIT_ALONE(8), UNIT_ALONE(9), UNIT_ALONE(12),
};
/* Tenx TP6911 headset: the per-channel controls of its feature unit don't work */
static const struct UacControlFix TenxFixes[] =
{
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_NONE, .ucx_Channel = 1 },
    { .ucx_Fix = UACX_LEAVE_ALONE, .ucx_Entity = EVERY_ENTITY, .ucx_Kind = UACC_NONE, .ucx_Channel = 2 },
};
/* Electrix Ebox-44: its real controls are vendor requests */
static const struct UacControlFix Ebox44Fixes[] =
{
    UNIT_ALONE(4), UNIT_ALONE(6), UNIT_ALONE(7), UNIT_ALONE(10), UNIT_ALONE(11),
};

/* SB MP3+ and Hercules Muse Pocket LT: feature unit 9 is the master playback volume, though it looks like one
   speaker path; the MP3+'s monitors 13 and 14 span 47.81 dB up to 0 dB */
static const struct UacControlFix SbMp3Fixes[] =
{
    ROLE_FIX(9, UACRO_MASTER), UNIT_DB_SCALE(13, 12239), UNIT_DB_SCALE(14, 12239),
};
static const struct UacControlFix MusePocketFixes[] = { ROLE_FIX(9, UACRO_MASTER) };
/* SB Live! 24-bit External: feature unit 2 is PCM playback; 5 is the microphone capture level */
static const struct UacControlFix SbLive24Fixes[] = { ROLE_FIX(2, UACRO_MASTER), ROLE_FIX(5, UACRO_CAPTURE) };
/* ESI Maya44: feature unit 7 is the master playback, 10 the line capture, 2 a line-in monitor; its mixer units
   6 and 11 have no usable control bitmap */
static const struct UacControlFix Maya44Fixes[] =
{
    ROLE_FIX(7, UACRO_MASTER), ROLE_FIX(10, UACRO_CAPTURE), ROLE_FIX(2, UACRO_MONITOR), UNIT_ALONE(6), UNIT_ALONE(11),
};
/* Terratec Aureon 5.1 MkII: feature unit 9 is the master playback */
static const struct UacControlFix Aureon51Fixes[] = { ROLE_FIX(9, UACRO_MASTER) };
/* Corsair Virtuoso and HS80: unit 3 is the microphone capture and 6 the side tone; both look like the headset's
   main volume otherwise */
static const struct UacControlFix CorsairFixes[] = { ROLE_FIX(3, UACRO_CAPTURE), ROLE_FIX(6, UACRO_MONITOR) };

/* behaviour §5, §15: rate fixes. The Live! Cams list 16 kHz and run at 8 kHz */
static const struct UacRateRule LiveCamRates[] =
{
    { .urr_Kind = UACRR_REPLACE, .urr_Listed = 16000, .urr_Real = 8000 },
};
/* the C-Media 7.1 family: alternate 5, with one listed rate and 392-byte packets, says 48 kHz and runs at 96 */
static const struct UacRateRule CMedia96Rates[] =
{
    { .urr_Kind = UACRR_REPLACE, .urr_Listed = 48000, .urr_Real = 96000, .urr_Alternate = 5, .urr_MaxPacket = 392 },
};
/* Jabra Evolve 65: an alternate that lists several rates or a range runs at 48 kHz only */
static const struct UacRateRule Evolve65Rates[] = { { .urr_Kind = UACRR_ONE_UNLESS_SINGLE, .urr_Real = 48000 } };
/* SB Audigy 2 ZS: only the alternates that list exactly 48 kHz or exactly 96 kHz work */
static const struct UacRateRule AudigyRates[] =
{
    { .urr_Kind = UACRR_SINGLE_ONLY, .urr_Allowed = { 48000, 96000 } },
};

#define RATE_LIMITS(list)   .uqe_RateLimits = list, .uqe_RateLimitCount = CLS_COUNT(list)
#define STATUS_REMAPS(list) .uqe_StatusRemaps = list, .uqe_StatusRemapCount = CLS_COUNT(list)
#define RATE_RULES(list)    .uqe_RateRules = list, .uqe_RateRuleCount = CLS_COUNT(list)
#define CONTROL_FIXES(list) .uqe_ControlFixes = list, .uqe_ControlFixCount = CLS_COUNT(list)
#define ALC1220             CONTROL_FIXES(Alc1220Fixes)
#define LOGITECH_PAUSE      .uqe_RequestPause = 2
#define CORSAIR             CONTROL_FIXES(CorsairFixes)
#define PRESONUS            RATE_LIMITS(PresonusRates)
#define TRX40               STATUS_REMAPS(Trx40Remaps)

const struct UacQuirkEntry UacQuirkTable[] =
{
    /* behaviour §3: 20 ms after every class request */
    { .uqe_Vendor = 0x045e, .uqe_Product = 0x083c, .uqe_RequestPause = 20,
      .uqe_Bits = UACQ_NO_SUSPEND | UACQ_NO_RATE_READBACK, CONTROL_FIXES(MsUsbLinkFixes) },
    { .uqe_Vendor = 0x154e, .uqe_Product = 0x1002, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x154e, .uqe_Product = 0x1003, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x154e, .uqe_Product = 0x3005, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x154e, .uqe_Product = 0x3006, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x1852, .uqe_Product = 0x5062, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x1852, .uqe_Product = 0x5065, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x3255, .uqe_Product = 0x0000, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x2fc6, .uqe_Product = 0xf06b, .uqe_RequestPause = 20 },
    { .uqe_Vendor = 0x047f, .uqe_Product = 0x0ca1, .uqe_RequestPause = 20,
      .uqe_Bits = UACQ_NO_RATE_READBACK | UACQ_SYNC_AS_ADAPTIVE },
    { .uqe_Vendor = 0x047f, .uqe_Product = ANY, .uqe_RequestPause = 20, .uqe_Bits = UACQ_NO_RATE_READBACK },
    /* behaviour §3: 1 to 2 ms */
    { .uqe_Vendor = 0x07fd, .uqe_Product = 0x000b, .uqe_RequestPause = 1 }, /* and not its vendor's rate check */
    { .uqe_Vendor = 0x0951, .uqe_Product = 0x16ad, .uqe_RequestPause = 2 },
    { .uqe_Vendor = 0x0b0e, .uqe_Product = 0x0349, .uqe_RequestPause = 2 },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x0014, .uqe_RequestPause = 2, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x1686, .uqe_Product = 0x00dd, .uqe_RequestPause = 2 },
    { .uqe_Vendor = 0x2d95, .uqe_Product = 0x8011, .uqe_RequestPause = 2 },
    { .uqe_Vendor = 0x2d95, .uqe_Product = 0x8021, .uqe_RequestPause = 2 },
    { .uqe_Vendor = 0x2fc6, .uqe_Product = 0xf0b5, .uqe_RequestPause = 2 },
    { .uqe_Vendor = 0x2fc6, .uqe_Product = 0xf0b7, .uqe_RequestPause = 2 },
    /* the exception in its vendor: no pause */
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0af7, CONTROL_FIXES(ConstantCur) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0991, .uqe_RequestPause = 2, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS,
      CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x084c, LOGITECH_PAUSE, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x046d, .uqe_Product = ANY, .uqe_RequestPause = 2 },
    /* behaviour §3, §4: the Samsung AKG headset; never write its clock selector */
    { .uqe_Vendor = 0x04e8, .uqe_Product = 0xa051, .uqe_RequestPause = 6, .uqe_Bits = UACQ_NO_SELECTOR_WRITE },
    /* behaviour §3: control errors that are not */
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x3000, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS },
    { .uqe_Vendor = 0x2708, .uqe_Product = 0x0002, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS },
    { .uqe_Vendor = 0x30be, .uqe_Product = 0x0101, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS },
    { .uqe_Vendor = 0x06f8, .uqe_Product = 0xb000, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS },
    { .uqe_Vendor = 0x06f8, .uqe_Product = 0xd002, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS },
    { .uqe_Vendor = 0x08bb, .uqe_Product = 0x2702, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS, CONTROL_FIXES(LineXFixes) },
    { .uqe_Vendor = 0x13e5, .uqe_Product = 0x0001, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS },
    /* behaviour §4: clocks */
    { .uqe_Vendor = 0x154e, .uqe_Product = 0x500e, .uqe_Bits = UACQ_CLOCK_FIXED },
    { .uqe_Vendor = 0x0ecb, .uqe_Product = 0x205c, .uqe_Bits = UACQ_CLOCK_FIXED },
    { .uqe_Vendor = 0x0ecb, .uqe_Product = 0x2125, .uqe_Bits = UACQ_CLOCK_FIXED },
    { .uqe_Vendor = 0x0ecb, .uqe_Product = 0x2069, .uqe_Bits = UACQ_CLOCK_FIXED },
    /* behaviour §5: AudioTrak Optoplay says it has an endpoint rate control and has none */
    { .uqe_Vendor = 0x0a92, .uqe_Product = 0x0053, .uqe_Bits = UACQ_CLOCK_FIXED },
    { .uqe_Vendor = 0x07fd, .uqe_Product = 0x0004, .uqe_Bits = UACQ_SLOW_CLOCK | UACQ_VALID_ALTS },
    { .uqe_Vendor = 0x07fd, .uqe_Product = 0x0005, .uqe_Bits = UACQ_SLOW_CLOCK | UACQ_VALID_ALTS },
    /* behaviour §8: MOTU M Series rev 1 waits once before the first request */
    { .uqe_Vendor = 0x07fd, .uqe_Product = 0x0008, .uqe_Bits = UACQ_FIRST_REQUEST_DELAY | UACQ_VALID_ALTS },
    /* behaviour §5: MOTU checks rates against the valid alternate settings */
    { .uqe_Vendor = 0x07fd, .uqe_Product = ANY, .uqe_Bits = UACQ_VALID_ALTS },
    /* behaviour §5: RANGE unsupported */
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4241, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4242, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4244, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4246, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4247, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4248, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4249, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x424a, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x424b, HELIX },
    { .uqe_Vendor = 0x0e41, .uqe_Product = 0x4253, HELIX },
    { .uqe_Vendor = 0x19f7, .uqe_Product = 0x0011, HELIX },
    /* behaviour §5: rate limits per alternate */
    { .uqe_Vendor = 0x194f, .uqe_Product = 0x010c, PRESONUS },
    { .uqe_Vendor = 0x194f, .uqe_Product = 0x010d, PRESONUS },
    { .uqe_Vendor = 0x194f, .uqe_Product = 0x0107, PRESONUS },
    /* behaviour §15: Focusrite; the 1st Gen units and MV-SILICON designs
       under its vendor ID are not */
    { .uqe_Vendor = 0x1235, .uqe_Product = 0x8006 },
    { .uqe_Vendor = 0x1235, .uqe_Product = 0x800a },
    { .uqe_Vendor = 0x1235, .uqe_Product = 0x800c },
    { .uqe_Vendor = 0x1235, .uqe_Product = 0x8016 },
    { .uqe_Vendor = 0x1235, .uqe_Product = 0x801c },
    { .uqe_Vendor = 0x1235, .uqe_Product = ANY, .uqe_Manufacturer = "MV-SILICON" },
    { .uqe_Vendor = 0x1235, .uqe_Product = ANY, .uqe_Bits = FOCUSRITE },
    /* behaviour §5: interfaces to leave out */
    { .uqe_Vendor = 0x0424, .uqe_Product = 0xb832, .uqe_SkipInterfaces = 0x07 },
    { .uqe_Vendor = 0x0763, .uqe_Product = 0x2001, .uqe_SkipInterfaces = 0x4f },
    { .uqe_Vendor = 0x0763, .uqe_Product = 0x200d, .uqe_SkipInterfaces = 0x4f },
    { .uqe_Vendor = 0x0499, .uqe_Product = 0x150d, .uqe_SkipInterfaces = 0x10 },
    { .uqe_Vendor = 0x1c75, .uqe_Product = 0xaf20, .uqe_SkipInterfaces = 0x08 },
    /* behaviour §8: two 2.0 devices that need the 1.0 order */
    { .uqe_Vendor = 0x054c, .uqe_Product = 0x0b8c, .uqe_Bits = UACQ_LEGACY_ORDER },
    { .uqe_Vendor = 0x2522, .uqe_Product = 0x0007, .uqe_Bits = UACQ_LEGACY_ORDER },
    /* behaviour §6: fixed implicit partners */
    { .uqe_Vendor = 0x0763, .uqe_Product = 0x2030, .uqe_PartnerEndpoint = 0x81, .uqe_PartnerInterface = 3 },
    { .uqe_Vendor = 0x0763, .uqe_Product = 0x2080, .uqe_PartnerEndpoint = 0x81, .uqe_PartnerInterface = 2,
      CONTROL_FIXES(ConstantCur) },
    { .uqe_Vendor = 0x0763, .uqe_Product = 0x2081, .uqe_PartnerEndpoint = 0x81, .uqe_PartnerInterface = 2,
      CONTROL_FIXES(ConstantCur) },
    { .uqe_Vendor = 0x0499, .uqe_Product = 0x172f, .uqe_PartnerEndpoint = 0x81, .uqe_PartnerInterface = 2 },
    { .uqe_Vendor = 0x19f7, .uqe_Product = 0x000a, .uqe_PartnerEndpoint = 0x84, .uqe_PartnerInterface = 3 },
    { .uqe_Vendor = 0x1686, .uqe_Product = 0xf029, .uqe_PartnerEndpoint = 0x82, .uqe_PartnerInterface = 2 },
    /* behaviour §6: partner search */
    { .uqe_Vendor = 0x0499, .uqe_Product = 0x1506, .uqe_Bits = UACQ_PARTNER_SEARCH },
    { .uqe_Vendor = 0x0499, .uqe_Product = 0x1509, .uqe_Bits = UACQ_PARTNER_SEARCH, .uqe_SkipInterfaces = 0x10 },
    { .uqe_Vendor = 0x2b53, .uqe_Product = 0x0023, .uqe_Bits = UACQ_PARTNER_SEARCH },
    { .uqe_Vendor = 0x2b53, .uqe_Product = 0x0024, .uqe_Bits = UACQ_PARTNER_SEARCH },
    { .uqe_Vendor = 0x2b53, .uqe_Product = 0x0031, .uqe_Bits = UACQ_PARTNER_SEARCH },
    { .uqe_Vendor = 0x2b73, .uqe_Product = 0x0047, .uqe_Bits = UACQ_PARTNER_SEARCH | UACQ_PLAYBACK_FIRST },
    { .uqe_Vendor = 0x1397, .uqe_Product = 0x0507, BEHRINGER_UMC },
    { .uqe_Vendor = 0x1397, .uqe_Product = 0x0508, BEHRINGER_UMC },
    { .uqe_Vendor = 0x1397, .uqe_Product = 0x0509, BEHRINGER_UMC },
    { .uqe_Vendor = 0x20b1, .uqe_Product = 0x2009, .uqe_Bits = UACQ_NEVER_IMPLICIT },
    /* behaviour §6: feedback that jumps by about a frame */
    { .uqe_Vendor = 0x0644, .uqe_Product = 0x8038, TEAC_PAUSES, .uqe_Bits = UACQ_FB_FRAME_JUMP },
    { .uqe_Vendor = 0x1852, .uqe_Product = 0x5034, .uqe_Bits = UACQ_FB_FRAME_JUMP },
    /* behaviour §8: pitch, alternate 0, full re-setup */
    { .uqe_Vendor = 0x3511, .uqe_Product = 0x2b1e, .uqe_Bits = UACQ_NO_PITCH },
    { .uqe_Vendor = 0x0525, .uqe_Product = 0xa4ad, .uqe_Bits = UACQ_NEVER_ALT0 },
    /* behaviour §8, §15: the USB-C headsets that want 50 ms after SET_INTERFACE and the full set-up at every restart */
    { .uqe_Vendor = 0x001f, .uqe_Product = 0x0b21, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x001f, .uqe_Product = 0x0b23, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0020, .uqe_Product = 0x0b21, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0124, .uqe_Product = 0x0c21, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x05ac, .uqe_Product = 0x110b, .uqe_Manufacturer = "JKY Technology", HEADSET_PAUSE,
      .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0624, .uqe_Product = 0x3d3f, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0666, .uqe_Product = 0x0880, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x12d1, .uqe_Product = 0x3a07, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP,
      CONTROL_FIXES(HuaweiHeadsetFixes) },
    { .uqe_Vendor = 0x25aa, .uqe_Product = 0x600b, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x3302, .uqe_Product = 0x17c2, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x36f9, .uqe_Product = 0xc009, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x3c20, .uqe_Product = 0x3d21, HEADSET_PAUSE, .uqe_Bits = UACQ_FULL_RESETUP },
    /* behaviour §8, §15: TEAC and Esoteric; the Model 12 takes no pauses */
    { .uqe_Vendor = 0x0644, .uqe_Product = 0x805f, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0644, .uqe_Product = 0x8044, TEAC_PAUSES, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0644, .uqe_Product = 0x806b, TEAC_PAUSES, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0644, .uqe_Product = 0x806c, TEAC_PAUSES, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0644, .uqe_Product = 0x807d, TEAC_PAUSES, .uqe_Bits = UACQ_FULL_RESETUP },
    { .uqe_Vendor = 0x0644, .uqe_Product = ANY, TEAC_PAUSES },
    { .uqe_Vendor = 0x23ba, .uqe_Product = ANY, TEAC_PAUSES, .uqe_Bits = UACQ_FB_SKIP_FIRST },
    /* behaviour §14: never suspend while bound */
    { .uqe_Vendor = 0x17aa, .uqe_Product = 0x1046, .uqe_Bits = UACQ_NO_SUSPEND, ALC1220 },
    { .uqe_Vendor = 0x17aa, .uqe_Product = 0x104d, .uqe_Bits = UACQ_NO_SUSPEND },
    { .uqe_Vendor = 0x09da, .uqe_Product = 0x2695, .uqe_Bits = UACQ_NO_SUSPEND | UACQ_NO_RATE_READBACK },
    /* behaviour §11: wrong originators */
    { .uqe_Vendor = 0x0b05, .uqe_Product = 0x1916, TRX40, ALC1220 },
    { .uqe_Vendor = 0x0414, .uqe_Product = 0xa002, TRX40, ALC1220 },
    { .uqe_Vendor = 0x0db0, .uqe_Product = 0x0d64, TRX40, ALC1220 },
    { .uqe_Vendor = 0x0414, .uqe_Product = 0xa00d, STATUS_REMAPS(B450Remaps) },
    /* behaviour §10: controls to leave alone, and values written at bind */
    { .uqe_Vendor = 0x27ac, .uqe_Product = 0x1000, CONTROL_FIXES(FeatureUnit10Alone) },
    { .uqe_Vendor = 0x25c4, .uqe_Product = 0x0003, CONTROL_FIXES(FeatureUnit10Alone) },
    { .uqe_Vendor = 0x047f, .uqe_Product = 0xc010, .uqe_RequestPause = 20, .uqe_Bits = UACQ_NO_RATE_READBACK,
      CONTROL_FIXES(GameComFixes) },
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x3048, CONTROL_FIXES(Sb0500Fixes) },
    { .uqe_Vendor = 0x0c45, .uqe_Product = 0x1158, CONTROL_FIXES(OpticalAdapterFixes) },
    { .uqe_Vendor = 0x1130, .uqe_Product = 0xf211, CONTROL_FIXES(TenxFixes) },
    { .uqe_Vendor = 0x200c, .uqe_Product = 0x1018, CONTROL_FIXES(Ebox44Fixes) },
    { .uqe_Vendor = 0x0b05, .uqe_Product = 0x1917, ALC1220 },
    { .uqe_Vendor = 0x0414, .uqe_Product = 0xa001, ALC1220 },
    { .uqe_Vendor = 0x0db0, .uqe_Product = 0x543d, ALC1220 },
    { .uqe_Vendor = 0x26ce, .uqe_Product = 0x0a01, ALC1220 },
    { .uqe_Vendor = 0x0bda, .uqe_Product = 0x4014, CONTROL_FIXES(DellWd15Fixes) },
    /* behaviour §10: range fixes */
    /* the LifeChat LX-3000 is the exception in its vendor: its endpoint's rate can be read back */
    { .uqe_Vendor = 0x045e, .uqe_Product = 0x070f, CONTROL_FIXES(LifeChatFixes) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x09a4, LOGITECH_PAUSE, .uqe_Bits = UACQ_IGNORE_CTRL_ERRORS,
      CONTROL_FIXES(QuickCamE3500Fixes) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0807, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0808, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0809, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0819, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x081d, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0825, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x08ca, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x09a2, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x081b, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0826, LOGITECH_PAUSE, CONTROL_FIXES(Resolution384) },
    { .uqe_Vendor = 0x03f0, .uqe_Product = 0x654a, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(Resolution16) },
    { .uqe_Vendor = 0x1224, .uqe_Product = 0x2a25, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(Resolution16) },
    { .uqe_Vendor = 0x1bcf, .uqe_Product = 0x2281, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(Resolution16) },
    { .uqe_Vendor = 0x1bcf, .uqe_Product = 0x2283, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(Resolution16) },
    { .uqe_Vendor = 0x3443, .uqe_Product = 0x930d, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(Resolution16) },
    { .uqe_Vendor = 0x3302, .uqe_Product = 0x12db, CONTROL_FIXES(Quark2Fixes) },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x0103, CONTROL_FIXES(Cm102Fixes) },
    { .uqe_Vendor = 0x0e6f, .uqe_Product = 0x0249, CONTROL_FIXES(RiffmasterFixes) },
    { .uqe_Vendor = 0x0e6f, .uqe_Product = 0x024a, CONTROL_FIXES(RiffmasterFixes) },
    { .uqe_Vendor = 0x31b2, .uqe_Product = 0x0111, CONTROL_FIXES(JuJiuFixes) },
    /* behaviour §10: the lowest volume is mute, on playback, then on capture */
    { .uqe_Vendor = 0x19f7, .uqe_Product = 0x0003, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x1038, .uqe_Product = 0x1294, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x1532, .uqe_Product = 0x055e, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x000c, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x046d, .uqe_Product = 0x0a8f, LOGITECH_PAUSE, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0572, .uqe_Product = 0x1b08, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0572, .uqe_Product = 0x1b09, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x0012, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0e0b, .uqe_Product = 0xfa01, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x2d99, .uqe_Product = 0x0026, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x339b, .uqe_Product = 0x3a07, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0bda, .uqe_Product = 0x498a, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x2a70, .uqe_Product = 0x1881, CONTROL_FIXES(LowestIsMute) },
    { .uqe_Vendor = 0x0b05, .uqe_Product = 0x18a6, CONTROL_FIXES(LowestIsMute) },
    /* behaviour §10: dB scale fixes */
    { .uqe_Vendor = 0x05a7, .uqe_Product = 0x1020, .uqe_Bits = UACQ_NO_RATE_READBACK,
      CONTROL_FIXES(BoseCompanion5Fixes) },
    { .uqe_Vendor = 0x05a7, .uqe_Product = 0x40fa, CONTROL_FIXES(BoseRevolveFixes) },
    { .uqe_Vendor = 0x1532, .uqe_Product = 0x0552, CONTROL_FIXES(BarracudaFixes) },
    { .uqe_Vendor = 0x1395, .uqe_Product = 0x0025, CONTROL_FIXES(SennheiserPc8Fixes) },
    /* behaviour §10: linear volumes */
    { .uqe_Vendor = 0x05fc, .uqe_Product = 0x0231, .uqe_Bits = UACQ_NO_RATE_READBACK, CONTROL_FIXES(LinearVolume) },
    { .uqe_Vendor = 0x84ef, .uqe_Product = 0x0082, CONTROL_FIXES(LinearVolume) },
    /* behaviour §10: GET_CUR answers a constant */
    { .uqe_Vendor = 0x040b, .uqe_Product = 0x0897, CONTROL_FIXES(ConstantCur) },
    { .uqe_Vendor = 0x1038, .uqe_Product = 0x2232, CONTROL_FIXES(ConstantCur) },
    { .uqe_Vendor = 0x1377, .uqe_Product = 0x6004, CONTROL_FIXES(ConstantCur) },
    { .uqe_Vendor = 0x2d99, .uqe_Product = 0xa024, CONTROL_FIXES(ConstantCur) },
    /* behaviour §5, §15: an endpoint's rate is not read back */
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x4080, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x0499, .uqe_Product = 0x3108, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x04d8, .uqe_Product = 0xfeea, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x0556, .uqe_Product = 0x0014, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x05a3, .uqe_Product = 0x9420, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x0711, .uqe_Product = 0x5800, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x074d, .uqe_Product = 0x3553, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x0c45, .uqe_Product = 0x6340, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x0c45, .uqe_Product = 0x636b, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x1101, .uqe_Product = 0x0003, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x1395, .uqe_Product = 0x740a, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x17ef, .uqe_Product = 0x3083, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x1901, .uqe_Product = 0x0191, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x19f7, .uqe_Product = 0x0035, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x1ff7, .uqe_Product = 0x0f81, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x21b4, .uqe_Product = 0x0081, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x2912, .uqe_Product = 0x30c8, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x413c, .uqe_Product = 0xa506, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x045e, .uqe_Product = ANY, .uqe_Bits = UACQ_NO_RATE_READBACK },
    { .uqe_Vendor = 0x1de7, .uqe_Product = ANY, .uqe_Bits = UACQ_NO_RATE_READBACK },
    /* behaviour §6: sync types that are wrong */
    { .uqe_Vendor = 0x077d, .uqe_Product = 0x07af, .uqe_Bits = UACQ_SYNC_AS_ADAPTIVE },
    /* behaviour §5, §15: rates listed wrongly */
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x4064, RATE_RULES(LiveCamRates) },
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x4068, RATE_RULES(LiveCamRates) },
    { .uqe_Vendor = 0x0b0e, .uqe_Product = 0x030b, RATE_RULES(Evolve65Rates) },
    { .uqe_Vendor = 0x0b0e, .uqe_Product = 0x030c, RATE_RULES(Evolve65Rates) },
    { .uqe_Vendor = 0x0ccd, .uqe_Product = 0x00b1, RATE_RULES(CMedia96Rates) },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x0078, RATE_RULES(CMedia96Rates) },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x0102, .uqe_Bits = UACQ_NO_RATE_READBACK, RATE_RULES(CMedia96Rates) },
    { .uqe_Vendor = 0x0d8c, .uqe_Product = 0x0201, RATE_RULES(CMedia96Rates) },
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x3061, RATE_RULES(AudigyRates) },
    /* behaviour §10, §15: what a unit really is */
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x3010, CONTROL_FIXES(SbMp3Fixes) },
    { .uqe_Vendor = 0x041e, .uqe_Product = 0x3040, CONTROL_FIXES(SbLive24Fixes) },
    { .uqe_Vendor = 0x06f8, .uqe_Product = 0xc000, CONTROL_FIXES(MusePocketFixes) },
    { .uqe_Vendor = 0x0a92, .uqe_Product = 0x0091, CONTROL_FIXES(Maya44Fixes) },
    { .uqe_Vendor = 0x2573, .uqe_Product = 0x0008, CONTROL_FIXES(Maya44Fixes) },
    { .uqe_Vendor = 0x0ccd, .uqe_Product = 0x0028, CONTROL_FIXES(Aureon51Fixes) },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a3d, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a3e, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a3f, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a40, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a41, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a42, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a43, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a44, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a6a, CORSAIR },
    { .uqe_Vendor = 0x1b1c, .uqe_Product = 0x0a6b, CORSAIR },
};

const ULONG UacQuirkTableSize = CLS_COUNT(UacQuirkTable);

/* Bit names for the dump and the device window, in bit order */
static const char *const UacQuirkNames[UACQ_BITS] =
{
    "ignore control errors",
    "no selector writes",
    "clock fixed",
    "slow clock switch",
    "48 kHz only",
    "rate pairs per alternate",
    "legacy order",
    "valid alternates",
    "partner search",
    "prefer implicit feedback",
    "never implicit",
    "playback first",
    "frame-jump feedback",
    "skip first feedback",
    "no pitch",
    "full re-setup",
    "never alternate 0",
    "first request delay",
    "no suspend",
    "no rate read-back",
    "sync types as adaptive",
};

/**
 * uacQuirkMatchesString() - Tell whether a row's string prefix holds.
 * @entry: the row.
 * @manufacturer: the device's manufacturer string, or NULL.
 *
 * Return: TRUE if the row has no prefix, or the string starts with it.
 */
static BOOL uacQuirkMatchesString(const struct UacQuirkEntry *entry, const char *manufacturer)
{
    if(!entry->uqe_Manufacturer)
    {
        return TRUE;
    }
    return manufacturer && !strncmp(manufacturer, entry->uqe_Manufacturer, strlen(entry->uqe_Manufacturer));
}

/**
 * uacQuirkMatchesProduct() - Tell whether a row is a device's own.
 * @entry: the row.
 * @vendor: the device's idVendor.
 * @product: its idProduct.
 * @manufacturer: its manufacturer string, or NULL.
 *
 * Return: TRUE for a row with the device's IDs whose string prefix holds.
 */
static BOOL uacQuirkMatchesProduct(const struct UacQuirkEntry *entry, UWORD vendor, UWORD product,
                                   const char *manufacturer)
{
    return (entry->uqe_Vendor == vendor) && (entry->uqe_Product == product) &&
           uacQuirkMatchesString(entry, manufacturer);
}

/**
 * uacQuirkMatchesVendor() - Tell whether a row is a device's vendor rule.
 * @entry: the row.
 * @vendor: the device's idVendor.
 * @product: its idProduct, unused: a vendor row covers every product.
 * @manufacturer: its manufacturer string, or NULL.
 *
 * Return: TRUE for a row of the device's vendor for any product whose string
 * prefix holds.
 */
static BOOL uacQuirkMatchesVendor(const struct UacQuirkEntry *entry, UWORD vendor, UWORD product,
                                  const char *manufacturer)
{
    (void) product;
    return (entry->uqe_Vendor == vendor) && (entry->uqe_Product == UACQ_ANY_PRODUCT) &&
           uacQuirkMatchesString(entry, manufacturer);
}

typedef BOOL (*UacQuirkFinder)(const struct UacQuirkEntry *entry, UWORD vendor, UWORD product,
                               const char *manufacturer);

/**
 * uacQuirkFind() - Find a device's row: its own first, then its vendor's.
 * @vendor: the device's idVendor.
 * @product: its idProduct.
 * @manufacturer: its manufacturer string, or NULL.
 *
 * Return: the row, or NULL if neither exists.
 */
static const struct UacQuirkEntry *uacQuirkFind(UWORD vendor, UWORD product, const char *manufacturer)
{
    static const UacQuirkFinder Finders[] = { uacQuirkMatchesProduct, uacQuirkMatchesVendor };

    for(ULONG finder = 0; finder < CLS_COUNT(Finders); finder++)
    {
        for(ULONG i = 0; i < UacQuirkTableSize; i++)
        {
            if(Finders[finder](&UacQuirkTable[i], vendor, product, manufacturer))
            {
                return &UacQuirkTable[i];
            }
        }
    }
    return NULL;
}

/**
 * uacQuirkLookup() - Give a device the quirk set the table holds for it.
 * @vendor: the device's idVendor.
 * @product: its idProduct.
 * @manufacturer: its manufacturer string, or NULL if it has none.
 * @quirks: the set to fill; all clear for a device without a row.
 */
void uacQuirkLookup(UWORD vendor, UWORD product, const char *manufacturer, struct UacQuirks *quirks)
{
    const struct UacQuirkEntry *entry = uacQuirkFind(vendor, product, manufacturer);

    memset(quirks, 0, sizeof(*quirks));
    if(!entry)
    {
        return;
    }
    quirks->uq_Bits = entry->uqe_Bits;
    quirks->uq_SkipInterfaces = entry->uqe_SkipInterfaces;
    quirks->uq_RateLimits = entry->uqe_RateLimits;
    quirks->uq_RateLimitCount = entry->uqe_RateLimitCount;
    quirks->uq_ControlFixes = entry->uqe_ControlFixes;
    quirks->uq_ControlFixCount = entry->uqe_ControlFixCount;
    quirks->uq_StatusRemaps = entry->uqe_StatusRemaps;
    quirks->uq_StatusRemapCount = entry->uqe_StatusRemapCount;
    quirks->uq_RateRules = entry->uqe_RateRules;
    quirks->uq_RateRuleCount = entry->uqe_RateRuleCount;
    quirks->uq_RequestPause = entry->uqe_RequestPause;
    quirks->uq_InterfacePause = entry->uqe_InterfacePause;
    quirks->uq_PartnerEndpoint = entry->uqe_PartnerEndpoint;
    quirks->uq_PartnerInterface = entry->uqe_PartnerInterface;
}

/**
 * uacQuirkForce() - Put the user's fixes on top of a quirk set (design §14.3).
 * @quirks: the set, as the table gave it.
 * @forcedOn: bits the settings force on.
 * @forcedOff: bits the settings force off.
 * @requestPause: the settings' request pause in ms, or UACQ_PAUSE_BUILT_IN.
 * @interfacePause: the settings' SET_INTERFACE pause, or UACQ_PAUSE_BUILT_IN.
 *
 * A bit both forced on and forced off ends up on. The forced masks are kept,
 * so the dump can say where each bit came from.
 */
void uacQuirkForce(struct UacQuirks *quirks, ULONG forcedOn, ULONG forcedOff, UBYTE requestPause,
                   UBYTE interfacePause)
{
    quirks->uq_Bits = (quirks->uq_Bits & ~forcedOff) | forcedOn;
    quirks->uq_ForcedOn = forcedOn;
    quirks->uq_ForcedOff = forcedOff & ~forcedOn;
    if(requestPause != UACQ_PAUSE_BUILT_IN)
    {
        quirks->uq_RequestPause = requestPause;
    }
    if(interfacePause != UACQ_PAUSE_BUILT_IN)
    {
        quirks->uq_InterfacePause = interfacePause;
    }
}

/**
 * uacQuirkName() - Name a quirk bit.
 * @bit: the bit number, 0 to UACQ_BITS - 1.
 *
 * Return: its name, or NULL for a number past the last bit.
 */
const char *uacQuirkName(ULONG bit)
{
    return (bit < UACQ_BITS) ? UacQuirkNames[bit] : NULL;
}

/**
 * uacQuirkFixMatches() - Tell whether a control fix applies to a control: its
 * entity (or every entity), its kind (or every kind) and its channel (or
 * every channel) all match.
 * @fix: the fix.
 * @control: the control.
 *
 * Return: TRUE if it applies.
 */
BOOL uacQuirkFixMatches(const struct UacControlFix *fix, const struct UacControl *control)
{
    return ((fix->ucx_Entity == UAC_FIX_EVERY_ENTITY) || (fix->ucx_Entity == control->uct_Entity)) &&
           ((fix->ucx_Kind == UACC_NONE) || (fix->ucx_Kind == control->uct_Kind)) &&
           ((fix->ucx_Channel == UAC_FIX_EVERY_CHANNEL) || (fix->ucx_Channel == control->uct_Channel));
}

/**
 * uacQuirkLeavesAlone() - Tell whether the quirk set says to leave a control
 * alone (behaviour §10): the class never reads or writes it, and the port map
 * gives it to nobody, so AHI falls back to the next unit's control or to
 * software volume.
 * @quirks: the device's quirk set.
 * @control: the control.
 *
 * Return: TRUE if it is left alone.
 */
BOOL uacQuirkLeavesAlone(const struct UacQuirks *quirks, const struct UacControl *control)
{
    for(ULONG i = 0; i < quirks->uq_ControlFixCount; i++)
    {
        const struct UacControlFix *fix = &quirks->uq_ControlFixes[i];

        if((fix->ucx_Fix == UACX_LEAVE_ALONE) && uacQuirkFixMatches(fix, control))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacQuirkRoleEntity() - Find the unit the quirk set gives a role (behaviour
 * §10, "control meanings").
 * @quirks: the device's quirk set.
 * @role: the UACRO_* role.
 *
 * Return: the unit's ID, or 0 if the set gives no unit that role.
 */
UacEntityId uacQuirkRoleEntity(const struct UacQuirks *quirks, enum UacRole role)
{
    for(ULONG i = 0; i < quirks->uq_ControlFixCount; i++)
    {
        const struct UacControlFix *fix = &quirks->uq_ControlFixes[i];

        if((fix->ucx_Fix == UACX_ROLE) && (fix->ucx_Role == role))
        {
            return fix->ucx_Entity;
        }
    }
    return 0;
}

/**
 * uacQuirkHasRole() - Tell whether the quirk set gives a unit a role: such a
 * unit is that level's and no other's, whatever the graph suggests.
 * @quirks: the device's quirk set.
 * @entity: the unit's ID.
 *
 * Return: TRUE if it has one.
 */
BOOL uacQuirkHasRole(const struct UacQuirks *quirks, UacEntityId entity)
{
    for(ULONG i = 0; i < quirks->uq_ControlFixCount; i++)
    {
        const struct UacControlFix *fix = &quirks->uq_ControlFixes[i];

        if((fix->ucx_Fix == UACX_ROLE) && (fix->ucx_Entity == entity))
        {
            return TRUE;
        }
    }
    return FALSE;
}
