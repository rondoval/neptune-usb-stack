/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the AHI front end
 *----------------------------------------------------------------------------
 * Amiga. AHI, the Amiga's audio system, reaches a sound card through a
 * sub-driver: a library, here usbaudio2.audio, that ahi.device calls. A
 * program picks a mode from AHI's database, where the class put one per
 * thing a device can do, each named by an AudioID; AllocAudio opens the
 * mode, Start and Stop run it, FreeAudio closes it.
 *
 * AHI mixes (AHISF_MIXING): for each pass, a run of frames, AHI's mixer
 * fills the driver's buffer with the program's sounds. A pass follows the
 * program's player rate, its tick: the player hook runs once a pass, before
 * the mixer. AHI 6 adds a pre-timer hook, which can ask for a pass's mixing
 * to be skipped, and a post-timer hook at its end. The program gets what is
 * recorded through the sampler hook. The device's clock times the passes,
 * so there is no AHISF_TIMING.
 *
 * Here AllocAudio, FreeAudio, Start and Stop become commands to the binding
 * task (design §11.3); Update sets the pass length directly, as no request
 * is needed; GetAttr is answered from the port map. HardwareControl, AHI's
 * five controls (output volume, input gain, monitor volume, input, output),
 * hands a value to the binding task without waiting, so it is safe from an
 * interrupt, and answers a query with the value in force (design §12.3).
 * The hooks run from the mix context, which the engine runs once a pass
 * (design §9.7); recording reaches the sampler hook a record block at a
 * time.
 */

#include <exec/execbase.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <devices/ahi.h>
#include <libraries/ahi_sub.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>
#include <proto/utility.h>

#include "ahi/uac_ahi.h"
#include "common/cls_count.h"
#include "common/cls_memory.h"
#include "engine/uac_engine.h"
#include "portmap/uac_attr.h"
#include "ports/uac_amiga.h"

#define UAC_AHI_PLAYER       (50 << 16)   /* a player rate for an AHI that gives none, 16.16 Hz */
#define UAC_AHI_MOST_PASS    65535        /* AHI never mixes more at once */

/* An AHI caller's open audio control */
struct UacAhiAudio
{
    struct UacAhiBase *uaa_Base;          /* the sub-driver; its class base is where commands go */
    struct Library *uaa_UtilityBase;      /* for the mix context's hook calls, which get only the control */
    struct UacOpenPair *uaa_Pair;         /* OPEN's reply, NULL before it; valid until CLOSE (design §11.2) */
    ULONG uaa_AudioID;                    /* the mode's, from AHI's database tags (design §11.2) */
    ULONG uaa_Type;                       /* the AHIST_* type the mode mixes; Start plays only that */
    ULONG uaa_Running;                    /* AHISF_PLAY, AHISF_RECORD started and not stopped: Update, Stop */
    struct AHIRecordMessage uaa_Record;   /* the mix context's message to the sampler hook, reused per block */
    enum UacModeKind uaa_Kind;            /* from OPEN: the KindFormats row (flags, type, frame) */
    UBYTE uaa_Pad;                        /* padding: keeps uaa_Records word-aligned */
    BOOL uaa_Records;                     /* the pair has a record half: AHISF_CANRECORD, else no recording */
};

/* What AHI gets for each kind of mode: its flags and the buffer type it then mixes (AHI's audioctrl.c) */
static const struct
{
    ULONG uak_Flags;                    /* AllocAudio's answer: AHISF_MIXING and what the mode knows */
    ULONG uak_Type;                     /* the AHIST_* buffer type AHI mixes for it */
    UBYTE uak_FrameBytes;               /* a frame of that type, in bytes */
} KindFormats[UACM_KINDS] =
{
    [UACM_MONO] = { AHISF_MIXING, AHIST_M16S, 2 },
    [UACM_MONO_HIFI] = { AHISF_MIXING | AHISF_KNOWHIFI, AHIST_M32S, 4 },
    [UACM_STEREO] = { AHISF_MIXING | AHISF_KNOWSTEREO, AHIST_S16S, 4 },
    [UACM_STEREO_HIFI] = { AHISF_MIXING | AHISF_KNOWSTEREO | AHISF_KNOWHIFI, AHIST_S32S, 8 },
    [UACM_SURROUND] = { AHISF_MIXING | AHISF_KNOWSTEREO | AHISF_KNOWHIFI | AHISF_KNOWMULTICHANNEL, AHIST_L7_1, 32 },
    [UACM_RECORD] = { AHISF_MIXING | AHISF_KNOWSTEREO, AHIST_S16S, 4 },
};

/**
 * uacAhiUtility() - Give a hook call from the mix context utility.library:
 * the call gets only AHI's audio control, whose driver state keeps it.
 * @control: the audio control.
 *
 * Return: utility.library.
 */
static struct Library *uacAhiUtility(const struct AHIAudioCtrlDrv *control)
{
    return ((const struct UacAhiAudio *) control->ahiac_DriverData)->uaa_UtilityBase;
}

/**
 * uacAhiPlayer() - The mix context's player call: AHI's player hook, if the
 * program gave one.
 * @audio: the audio control.
 */
static void uacAhiPlayer(APTR audio)
{
    struct AHIAudioCtrlDrv *control = audio;
    struct Library *UtilityBase = uacAhiUtility(control);

    if(control->ahiac_PlayerFunc)
    {
        CallHookPkt(control->ahiac_PlayerFunc, control, NULL);
    }
}

/**
 * uacAhiPreTimer() - The mix context's overload guard: AHI 6's pre-timer
 * hook.
 * @audio: the audio control.
 *
 * Return: TRUE when AHI wants the pass's mixing skipped.
 */
static BOOL uacAhiPreTimer(APTR audio)
{
    struct AHIAudioCtrlDrv *control = audio;
    struct Library *UtilityBase = uacAhiUtility(control);

    return (control->ahiac_PreTimerFunc && CallHookPkt(control->ahiac_PreTimerFunc, control, NULL)) ? TRUE : FALSE;
}

/**
 * uacAhiMix() - The mix context's mixing: the pass length, then AHI's mixer
 * into the engine's buffer.
 * @audio: the audio control.
 * @buffer: the mix buffer.
 * @frames: the pass.
 */
static void uacAhiMix(APTR audio, APTR buffer, ULONG frames)
{
    struct AHIAudioCtrlDrv *control = audio;
    struct Library *UtilityBase = uacAhiUtility(control);

    control->ahiac_BuffSamples = frames;
    CallHookPkt(control->ahiac_MixerFunc, control, buffer);
}

/**
 * uacAhiPostTimer() - The mix context's end of a pass: AHI 6's post-timer
 * hook.
 * @audio: the audio control.
 */
static void uacAhiPostTimer(APTR audio)
{
    struct AHIAudioCtrlDrv *control = audio;
    struct Library *UtilityBase = uacAhiUtility(control);

    if(control->ahiac_PostTimerFunc)
    {
        CallHookPkt(control->ahiac_PostTimerFunc, control, NULL);
    }
}

/**
 * uacAhiSampler() - The mix context's record block: AHI's sampler hook with
 * the block as 16-bit stereo (design §9.7); the block stays untouched until
 * the next one goes.
 * @audio: the audio control.
 * @buffer: the block.
 * @frames: its frames.
 */
static void uacAhiSampler(APTR audio, WORD *buffer, ULONG frames)
{
    struct AHIAudioCtrlDrv *control = audio;
    struct UacAhiAudio *driver = control->ahiac_DriverData;
    struct Library *UtilityBase = uacAhiUtility(control);

    driver->uaa_Record.ahirm_Type = AHIST_S16S;
    driver->uaa_Record.ahirm_Buffer = buffer;
    driver->uaa_Record.ahirm_Length = frames;
    if(control->ahiac_SamplerFunc)
    {
        CallHookPkt(control->ahiac_SamplerFunc, control, &driver->uaa_Record);
    }
}

static const struct UacMixOps AhiMixOps = { uacAhiPlayer, uacAhiPreTimer, uacAhiMix, uacAhiPostTimer, uacAhiSampler };

/**
 * uacAhiCommand() - Send a command for an audio control's mode.
 * @audio: the audio control's state.
 * @command: the command.
 *
 * Return: its result.
 */
static LONG uacAhiCommand(struct UacAhiAudio *audio, struct UacCommand *command)
{
    return uacGlueCommand(audio->uaa_Base->uab_ClassBase, audio->uaa_AudioID, command);
}

/**
 * uacAhiLongestPass() - Give the longest pass AHI may ask for: a pass at the
 * lowest player rate the program declared (it may raise the rate, never
 * lower it), plus the frame a carried fraction can add (uacPassLength()).
 * @control: the audio control.
 *
 * Return: frames.
 */
static ULONG uacAhiLongestPass(const struct AHIAudioCtrlDrv *control)
{
    ULONG player = control->ahiac_MinPlayerFreq ? control->ahiac_MinPlayerFreq
                 : control->ahiac_PlayerFreq ? control->ahiac_PlayerFreq : UAC_AHI_PLAYER;
    ULONG frames = uacPassLength(control->ahiac_MixFreq, player) + 1;

    return (frames < UAC_AHI_MOST_PASS) ? frames : UAC_AHI_MOST_PASS;
}

/**
 * uacAhiAllocAudio() - AHIsub_AllocAudio: open the mode's pair at the rate
 * nearest the one asked for (design §11.3).
 * @tags: the mode's database tags, with its key.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 *
 * Return: AHISF_MIXING and what the mode knows, or AHISF_ERROR; FreeAudio
 * follows either way.
 */
static ULONG uacAhiAllocAudio(struct TagItem *tags asm("a1"), struct AHIAudioCtrlDrv *control asm("a2"),
                              struct UacAhiBase *base asm("a6"))
{
    struct ExecBase *SysBase = base->uab_SysBase;
    struct Library *UtilityBase = base->uab_UtilityBase;
    struct UacAhiAudio *audio = AllocVec(sizeof(*audio), MEMF_PUBLIC | MEMF_CLEAR);
    ULONG pass = uacAhiLongestPass(control);

    control->ahiac_DriverData = audio;
    if(!audio)
    {
        return AHISF_ERROR;
    }
    audio->uaa_Base = base;
    audio->uaa_UtilityBase = UtilityBase;
    audio->uaa_AudioID = GetTagData(AHIDB_AudioID, AHI_INVALID_ID, tags);
    struct UacOpenArguments open = { .uoa_Mix = &AhiMixOps, .uoa_Audio = control, .uoa_AudioID = audio->uaa_AudioID,
                                     .uoa_Rate = control->ahiac_MixFreq, .uoa_PassFrames = pass };
    struct UacCommand command = { UACCMD_OPEN, 0, { .ucd_Open = open } };

    if(uacAhiCommand(audio, &command))
    {
        return AHISF_ERROR;
    }
    audio->uaa_Pair = command.ucd_Arguments.ucd_Open.uoa_Pair;
    audio->uaa_Kind = command.ucd_Arguments.ucd_Open.uoa_Kind;
    audio->uaa_Type = KindFormats[audio->uaa_Kind].uak_Type;
    audio->uaa_Records = command.ucd_Arguments.ucd_Open.uoa_Records;
    control->ahiac_MixFreq = command.ucd_Arguments.ucd_Open.uoa_Rate;
    control->ahiac_BuffSamples = pass;
    control->ahiac_BuffSize = uacMixBytes(pass, KindFormats[audio->uaa_Kind].uak_FrameBytes);
    return KindFormats[audio->uaa_Kind].uak_Flags | (audio->uaa_Records ? AHISF_CANRECORD : 0);
}

/**
 * uacAhiPairCommand() - Send a command about the audio control's pair.
 * @audio: the audio control's state, its pair open.
 * @code: UACCMD_START, UACCMD_STOP or UACCMD_CLOSE.
 * @playerFreq: START's player rate.
 * @directions: START's and STOP's AHISF_PLAY and AHISF_RECORD bits.
 *
 * Return: its result.
 */
static LONG uacAhiPairCommand(struct UacAhiAudio *audio, enum UacCommandCode code, ULONG playerFreq, ULONG directions)
{
    struct UacPairArguments pair = { .upa_Pair = audio->uaa_Pair, .upa_PlayerFreq = playerFreq,
                                     .upa_Directions = directions };
    struct UacCommand command = { code, 0, { .ucd_Pair = pair } };

    return uacAhiCommand(audio, &command);
}

/**
 * uacAhiFreeAudio() - AHIsub_FreeAudio: close the pair; safe after a failed
 * or repeated AllocAudio.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 */
static void uacAhiFreeAudio(struct AHIAudioCtrlDrv *control asm("a2"), struct UacAhiBase *base asm("a6"))
{
    struct ExecBase *SysBase = base->uab_SysBase;
    struct UacAhiAudio *audio = control->ahiac_DriverData;

    if(audio && audio->uaa_Pair)
    {
        uacAhiPairCommand(audio, UACCMD_CLOSE, 0, 0);
    }
    FreeVec(audio);
    control->ahiac_DriverData = NULL;
}

/**
 * uacAhiPlayback() - Give the playback whose mix context AHI's Disable and
 * Enable bracket.
 * @control: the audio control.
 *
 * Return: the open pair's playback, or NULL before the pair is open.
 */
static struct UacPlayback *uacAhiPlayback(const struct AHIAudioCtrlDrv *control)
{
    const struct UacAhiAudio *audio = control ? control->ahiac_DriverData : NULL;

    return (audio && audio->uaa_Pair) ? &audio->uaa_Pair->uop_Play : NULL;
}

/**
 * uacAhiDisable() - AHIsub_Disable: hold the pair's mix context off while AHI
 * changes a channel (design §9.7, §11.3); nests, and comes from any context.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 */
static void uacAhiDisable(struct AHIAudioCtrlDrv *control asm("a2"), struct UacAhiBase *base asm("a6"))
{
    struct UacPlayback *play = uacAhiPlayback(control);

    (void) base;
    if(play)
    {
        uacPlayHold(play);
    }
}

/**
 * uacAhiEnable() - AHIsub_Enable: end a hold; the last one lets a pass that
 * waited run.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 */
static void uacAhiEnable(struct AHIAudioCtrlDrv *control asm("a2"), struct UacAhiBase *base asm("a6"))
{
    struct UacPlayback *play = uacAhiPlayback(control);

    (void) base;
    if(play)
    {
        uacPlayLetGo(play);
    }
}

/**
 * uacAhiPlayerFreq() - Give the player rate the pass length comes from.
 * @control: the audio control.
 *
 * Return: its player rate, or 50 Hz when it has none, 16.16.
 */
static ULONG uacAhiPlayerFreq(const struct AHIAudioCtrlDrv *control)
{
    return control->ahiac_PlayerFreq ? (ULONG) control->ahiac_PlayerFreq : UAC_AHI_PLAYER;
}

/**
 * uacAhiDirections() - Give the directions of a Start that an audio
 * control's pair can run: playback, and recording when the pair has a
 * record half.
 * @audio: the audio control's state, or NULL.
 * @flags: AHISF_PLAY and AHISF_RECORD, as asked.
 *
 * Return: the directions asked that it can run; 0 without an open pair.
 */
static ULONG uacAhiDirections(const struct UacAhiAudio *audio, ULONG flags)
{
    if(!audio || !audio->uaa_Pair)
    {
        return 0;
    }
    return flags & (audio->uaa_Records ? UAC_DIRECTIONS : AHISF_PLAY);
}

/**
 * uacAhiStart() - AHIsub_Start: start playback, recording or both (design
 * §11.3); playback once AHI mixes the buffer type the pair was opened for.
 * A pair without a record half plays and leaves AHISF_RECORD alone.
 * @flags: AHISF_PLAY and AHISF_RECORD.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 *
 * Return: AHIE_OK, or AHIE_UNKNOWN when it can't start.
 */
static ULONG uacAhiStart(ULONG flags asm("d0"), struct AHIAudioCtrlDrv *control asm("a2"),
                         struct UacAhiBase *base asm("a6"))
{
    struct UacAhiAudio *audio = control->ahiac_DriverData;
    ULONG directions = uacAhiDirections(audio, flags);

    (void) base;
    if(!directions)
    {
        return (flags & UAC_DIRECTIONS) ? AHIE_UNKNOWN : AHIE_OK;
    }
    if(((directions & AHISF_PLAY) && (control->ahiac_BuffType != audio->uaa_Type)) ||
       uacAhiPairCommand(audio, UACCMD_START, uacAhiPlayerFreq(control), directions))
    {
        return AHIE_UNKNOWN;
    }
    audio->uaa_Running |= directions;
    return AHIE_OK;
}

/**
 * uacAhiUpdate() - AHIsub_Update: the pass length and low water from a new
 * player rate; no command and no request (design §11.3).
 * @flags: unused.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 *
 * Return: 0.
 */
static ULONG uacAhiUpdate(ULONG flags asm("d0"), struct AHIAudioCtrlDrv *control asm("a2"),
                          struct UacAhiBase *base asm("a6"))
{
    struct UacAhiAudio *audio = control->ahiac_DriverData;

    (void) flags;
    (void) base;
    if(audio && (audio->uaa_Running & AHISF_PLAY))
    {
        uacStreamPass(audio->uaa_Pair, uacAhiPlayerFreq(control));
    }
    return 0;
}

/**
 * uacAhiStop() - AHIsub_Stop: stop playback, recording or both; the pair's
 * transport stops with the last.
 * @flags: AHISF_PLAY and AHISF_RECORD.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 *
 * Return: 0.
 */
static ULONG uacAhiStop(ULONG flags asm("d0"), struct AHIAudioCtrlDrv *control asm("a2"),
                        struct UacAhiBase *base asm("a6"))
{
    struct UacAhiAudio *audio = control->ahiac_DriverData;
    ULONG directions = audio ? flags & audio->uaa_Running : 0;

    (void) base;
    if(directions)
    {
        uacAhiPairCommand(audio, UACCMD_STOP, 0, directions);
        audio->uaa_Running &= ~directions;
    }
    return 0;
}

/**
 * uacAhiUnknown() - AHIsub_SetVol, SetFreq, SetSound, SetEffect, LoadSound
 * and UnloadSound: AHI mixes, so AHI handles them.
 *
 * Return: AHIS_UNKNOWN.
 */
static ULONG uacAhiUnknown(void)
{
    return AHIS_UNKNOWN;
}

/* AHI's attributes and the port map's answers to them (design §11.4) */
static const struct
{
    Tag uat_Tag;                        /* AHI's attribute */
    enum UacAttribute uat_Attribute;    /* the port map's answer to it */
    BOOL uat_Text;                      /* the answer is a text, else a number */
} Attributes[] =
{
    { AHIDB_Bits, UACAT_BITS, FALSE }, { AHIDB_Frequencies, UACAT_FREQUENCIES, FALSE },
    { AHIDB_Frequency, UACAT_FREQUENCY, FALSE }, { AHIDB_Index, UACAT_INDEX, FALSE },
    { AHIDB_Record, UACAT_RECORD, FALSE }, { AHIDB_FullDuplex, UACAT_FULL_DUPLEX, FALSE },
    { AHIDB_Realtime, UACAT_REALTIME, FALSE }, { AHIDB_MaxRecordSamples, UACAT_MAX_RECORD_SAMPLES, FALSE },
    { AHIDB_MinOutputVolume, UACAT_MIN_OUTPUT_VOLUME, FALSE },
    { AHIDB_MaxOutputVolume, UACAT_MAX_OUTPUT_VOLUME, FALSE },
    { AHIDB_MinInputGain, UACAT_MIN_INPUT_GAIN, FALSE }, { AHIDB_MaxInputGain, UACAT_MAX_INPUT_GAIN, FALSE },
    { AHIDB_MinMonitorVolume, UACAT_MIN_MONITOR_VOLUME, FALSE },
    { AHIDB_MaxMonitorVolume, UACAT_MAX_MONITOR_VOLUME, FALSE },
    { AHIDB_Inputs, UACAT_INPUTS, FALSE }, { AHIDB_Input, UACAT_INPUT, TRUE },
    { AHIDB_Outputs, UACAT_OUTPUTS, FALSE }, { AHIDB_Output, UACAT_OUTPUT, TRUE },
};

/* The class's own strings; the version is the glue's */
static const struct
{
    Tag uas_Tag;                        /* AHI's attribute */
    const char *uas_Text;               /* the answer */
} Strings[] =
{
    { AHIDB_Author, "The Neptune USB stack" },
    { AHIDB_Copyright, "AROS Public License" },
};

/**
 * uacAhiString() - Answer an attribute that is one of the class's strings:
 * its version, its author, its licence.
 * @version: the class's version string.
 * @attribute: the AHIDB_* attribute.
 * @text: set to the string when it is one.
 *
 * Return: TRUE if it is one.
 */
static BOOL uacAhiString(const char *version, ULONG attribute, const char **text)
{
    if(attribute == AHIDB_Version)
    {
        *text = version;
        return TRUE;
    }
    for(ULONG i = 0; i < CLS_COUNT(Strings); i++)
    {
        if(Strings[i].uas_Tag == attribute)
        {
            *text = Strings[i].uas_Text;
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacAhiAudioID() - Give the mode a GetAttr asks about: the one its database
 * tags name, else the audio control's.
 * @UtilityBase: utility.library.
 * @tags: the mode's database tags, or NULL.
 * @control: the audio control, or NULL.
 *
 * Return: the AudioID; AHI_INVALID_ID for neither.
 */
static ULONG uacAhiAudioID(struct Library *UtilityBase, struct TagItem *tags, const struct AHIAudioCtrlDrv *control)
{
    const struct UacAhiAudio *audio = control ? control->ahiac_DriverData : NULL;

    if(tags)
    {
        return GetTagData(AHIDB_AudioID, AHI_INVALID_ID, tags);
    }
    return audio ? audio->uaa_AudioID : AHI_INVALID_ID;
}

/**
 * uacAhiGetAttr() - AHIsub_GetAttr: answer from the port map (design §11.4).
 * @attribute: the AHIDB_* attribute.
 * @argument: its index or frequency.
 * @fallback: what to answer for an attribute the class doesn't know.
 * @tags: the mode's database tags, with its AudioID, or NULL.
 * @control: the audio control, or NULL.
 * @base: the sub-driver (A6).
 *
 * Return: the answer: a number, or a string's address.
 */
static LONG uacAhiGetAttr(ULONG attribute asm("d0"), LONG argument asm("d1"), LONG fallback asm("d2"),
                          struct TagItem *tags asm("a1"), struct AHIAudioCtrlDrv *control asm("a2"),
                          struct UacAhiBase *base asm("a6"))
{
    ULONG audioID = uacAhiAudioID(base->uab_UtilityBase, tags, control);
    const char *text = NULL;
    LONG value = fallback;

    if(uacAhiString((const char *) base->uab_Library.lib_IdString, attribute, &text))
    {
        return (LONG) text;
    }
    for(ULONG i = 0; i < CLS_COUNT(Attributes); i++)
    {
        if((Attributes[i].uat_Tag == attribute) &&
           uacGlueAttr(base->uab_ClassBase, audioID, Attributes[i].uat_Attribute, argument, &value, &text))
        {
            return Attributes[i].uat_Text ? (LONG) text : value;
        }
    }
    return fallback;
}

/* AHI's five hardware controls and their queries (ahi_sub autodoc,
   AHIsub_HardwareControl), and the open pair's word each goes to */
static const struct
{
    Tag uhc_Set;
    Tag uhc_Query;
    enum UacAhiControl uhc_Control; /* the open pair's word it goes to */
} HardwareControls[] =
{
    { AHIC_OutputVolume, AHIC_OutputVolume_Query, UAHC_OUTPUT_VOLUME },
    { AHIC_InputGain, AHIC_InputGain_Query, UAHC_INPUT_GAIN },
    { AHIC_MonitorVolume, AHIC_MonitorVolume_Query, UAHC_MONITOR_VOLUME },
    { AHIC_Input, AHIC_Input_Query, UAHC_INPUT },
    { AHIC_Output, AHIC_Output_Query, UAHC_OUTPUT },
};

/**
 * uacAhiControlSet() - Hand one of AHI's values to the binding task (design
 * §12.3): the value, then its count, then the task's signal. Safe from an
 * interrupt.
 * @sysBase: exec.
 * @controls: the open pair's controls.
 * @which: UAHC_*.
 * @value: the value.
 */
static void uacAhiControlSet(struct ExecBase *sysBase, struct UacPairControls *controls, enum UacAhiControl which,
                             LONG value)
{
    struct ExecBase *SysBase = sysBase;

    controls->ucw_Value[which] = value;
    CLS_ORDER();
    controls->ucw_Asked[which]++;
    Signal((struct Task *) controls->ucw_Task, controls->ucw_Signal);
}

/**
 * uacAhiHardwareControl() - AHIsub_HardwareControl (design §11.5, §12.3): a
 * value goes to the binding task; a query answers the value in force, as
 * the open set it or AHI last did.
 * @attribute: an AHIC_* control or its query.
 * @argument: the value.
 * @control: the audio control.
 * @base: the sub-driver (A6).
 *
 * Return: TRUE for a value taken, a query's answer, FALSE for anything else.
 */
static LONG uacAhiHardwareControl(ULONG attribute asm("d0"), LONG argument asm("d1"),
                                  struct AHIAudioCtrlDrv *control asm("a2"), struct UacAhiBase *base asm("a6"))
{
    const struct UacAhiAudio *audio = control ? control->ahiac_DriverData : NULL;
    struct UacOpenPair *pair = audio ? audio->uaa_Pair : NULL;

    for(ULONG i = 0; pair && (i < CLS_COUNT(HardwareControls)); i++)
    {
        enum UacAhiControl which = HardwareControls[i].uhc_Control;

        if(attribute == HardwareControls[i].uhc_Query)
        {
            return pair->uop_Controls.ucw_Value[which];
        }
        if(attribute == HardwareControls[i].uhc_Set)
        {
            uacAhiControlSet(base->uab_SysBase, &pair->uop_Controls, which, argument);
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacAhiOpen() - The sub-driver's Open: counted.
 * @base: the sub-driver (A6).
 *
 * Return: the base.
 */
static struct UacAhiBase *uacAhiOpen(struct UacAhiBase *base asm("a6"))
{
    base->uab_Library.lib_OpenCnt++;
    base->uab_Library.lib_Flags &= ~LIBF_DELEXP;
    return base;
}

/**
 * uacAhiClose() - The sub-driver's Close: counted; the class removes it.
 * @base: the sub-driver (A6).
 *
 * Return: 0, no segment to unload.
 */
static BPTR uacAhiClose(struct UacAhiBase *base asm("a6"))
{
    base->uab_Library.lib_OpenCnt--;
    return 0;
}

/**
 * uacAhiExpunge() - The sub-driver's Expunge: never on its own; the class
 * removes it when it goes.
 * @base: the sub-driver (A6).
 *
 * Return: 0.
 */
static BPTR uacAhiExpunge(struct UacAhiBase *base asm("a6"))
{
    base->uab_Library.lib_Flags |= LIBF_DELEXP;
    return 0;
}

/**
 * uacAhiNull() - The reserved vector.
 *
 * Return: 0.
 */
static ULONG uacAhiNull(void)
{
    return 0;
}

/* The sub-driver's vectors for MakeLibrary(), in the order of AHI's
   ahi_sub_lib.sfd (bias 30): each row's LVO offset and AHI name */
static const APTR Vectors[] =
{
    (APTR) uacAhiOpen,              /* -6   Open */
    (APTR) uacAhiClose,             /* -12  Close */
    (APTR) uacAhiExpunge,           /* -18  Expunge */
    (APTR) uacAhiNull,              /* -24  reserved */
    (APTR) uacAhiAllocAudio,        /* -30  AHIsub_AllocAudio */
    (APTR) uacAhiFreeAudio,         /* -36  AHIsub_FreeAudio */
    (APTR) uacAhiDisable,           /* -42  AHIsub_Disable */
    (APTR) uacAhiEnable,            /* -48  AHIsub_Enable */
    (APTR) uacAhiStart,             /* -54  AHIsub_Start */
    (APTR) uacAhiUpdate,            /* -60  AHIsub_Update */
    (APTR) uacAhiStop,              /* -66  AHIsub_Stop */
    (APTR) uacAhiUnknown,           /* -72  AHIsub_SetVol */
    (APTR) uacAhiUnknown,           /* -78  AHIsub_SetFreq */
    (APTR) uacAhiUnknown,           /* -84  AHIsub_SetSound */
    (APTR) uacAhiUnknown,           /* -90  AHIsub_SetEffect */
    (APTR) uacAhiUnknown,           /* -96  AHIsub_LoadSound */
    (APTR) uacAhiUnknown,           /* -102 AHIsub_UnloadSound */
    (APTR) uacAhiGetAttr,           /* -108 AHIsub_GetAttr */
    (APTR) uacAhiHardwareControl,   /* -114 AHIsub_HardwareControl */
    (APTR) -1                       /* the table's end */
};

/**
 * uacAhiMake() - Make the sub-driver in memory and add it, held open by the
 * class (design §11.1).
 * @classBase: the class, passed back to the glue's functions.
 * @version: the class's version string, the library's ID string.
 * @sysBase: exec.
 * @utilityBase: utility.library, which the class holds open.
 *
 * Return: the sub-driver, or NULL.
 */
struct UacAhiBase *uacAhiMake(struct NepAudio2Base *classBase, const char *version, struct ExecBase *sysBase,
                              struct Library *utilityBase)
{
    struct ExecBase *SysBase = sysBase;
    struct UacAhiBase *base = (struct UacAhiBase *) MakeLibrary((APTR) Vectors, NULL, NULL, sizeof(*base), 0);

    if(!base)
    {
        return NULL;
    }
    base->uab_Library.lib_Node.ln_Type = NT_LIBRARY;
    base->uab_Library.lib_Node.ln_Name = (char *) UAC_AHI_LIBRARY;
    base->uab_Library.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    base->uab_Library.lib_Version = UAC_AHI_DRIVER_VERSION;
    base->uab_Library.lib_Revision = NEPTUNE_REVISION;
    base->uab_Library.lib_IdString = (STRPTR) version;
    base->uab_ClassBase = classBase;
    base->uab_SysBase = sysBase;
    base->uab_UtilityBase = utilityBase;
    Forbid();
    AddLibrary(&base->uab_Library);
    base->uab_Library.lib_OpenCnt++;
    Permit();
    return base;
}

/**
 * uacAhiRemove() - Remove the sub-driver when nobody but the class has it
 * open.
 * @base: the sub-driver, or NULL.
 *
 * Return: FALSE while AHI holds it.
 */
BOOL uacAhiRemove(struct UacAhiBase *base)
{
    struct ExecBase *SysBase = base ? base->uab_SysBase : NULL;

    if(!base)
    {
        return TRUE;
    }
    Forbid();
    if(base->uab_Library.lib_OpenCnt > 1)
    {
        Permit();
        return FALSE;
    }
    Remove(&base->uab_Library.lib_Node);
    Permit();
    /* MakeLibrary() allocated the vectors below the base and the base after them, in one block */
    ULONG vectors = base->uab_Library.lib_NegSize;

    FreeMem((UBYTE *) base - vectors, vectors + base->uab_Library.lib_PosSize);
    return TRUE;
}
