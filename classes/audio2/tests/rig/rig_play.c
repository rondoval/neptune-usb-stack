/*
 *----------------------------------------------------------------------------
 *              USBAudio2Test: AHI
 *----------------------------------------------------------------------------
 * MODES, PLAY, CONTROL, OPENS and HELD: what a program does with the class's
 * modes through AHI's low-level API (ahi.device opened with no unit, then
 * AHI_AllocAudioA() on a mode's AudioID, sounds loaded and played on
 * channels). AHI calls the class's sub-driver for each of these; the class's
 * dump of the mode's unit, taken while the mode plays, shows what the class
 * made of them.
 */

#include <exec/memory.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/ahi.h>

#include "rig.h"

#define RIG_NAME         64                 /* bytes of a mode's name, author, copyright or version */
#define RIG_KEY          32                 /* bytes of a "mode.<n>.<field>" key */
#define RIG_PLAY_DUMP    "RAM:uac2/play.dump"
#define RIG_CONTROL_DUMP "RAM:uac2/control.dump"
#define RIG_HELD_SILENCE 3                  /* s HELD plays on into silence once the unit is going */
#define RIG_OPENS        100                /* OPENS' count when COUNT is left out */
#define RIG_CHURN_BATCH  64                 /* PLAY CHURN's volume changes between looks at the clock */
#define RIG_FOR_SECONDS  (-1)               /* rp_Unit: play for rp_Seconds, not until a unit dies */
#define RIG_CONTROLS     5                  /* AHI's hardware controls CONTROL sets and asks */

/* What PLAY and HELD play, and how long the program holds the mode: so many seconds, or until its unit
   dies */
struct RigPlay
{
    struct Library *rp_Class;   /* usbaudio2.usbclass, opened: its dump, and the unit's state */
    ULONG rp_Mode;              /* the AudioID */
    ULONG rp_Rate;              /* the mix rate asked for, Hz */
    ULONG rp_Tone;              /* the tone, Hz */
    const char *rp_Dump;        /* the file the class's dump goes to */
    ULONG rp_Seconds;           /* with rp_Unit RIG_FOR_SECONDS: how long it plays */
    LONG rp_Unit;               /* RIG_FOR_SECONDS, or play until this unit's binding dies */
    ULONG rp_Ticks;             /* how long to wait for that at most */
    BOOL rp_Churn;              /* playing for seconds: set the channel's volume over and over meanwhile */
};

/* PLAY's arguments: MODE/A,RATE/N,SECONDS/N,TONE/N,TO/K,PRIORITY/N,CHURN/S */
struct RigPlayArguments
{
    const char *rpa_Mode;       /* the AudioID, hex with 0x */
    LONG *rpa_Rate;             /* the mix rate, Hz */
    LONG *rpa_Seconds;          /* how long it plays */
    LONG *rpa_Tone;             /* the tone, Hz */
    const char *rpa_To;         /* the file the dump goes to */
    LONG *rpa_Priority;         /* the rig's priority while it plays */
    LONG rpa_Churn;             /* TRUE: change the channel's volume over and over */
};

/* CONTROL's arguments: MODE/A,VOLUME/K,GAIN/K,MONITOR/K,INPUT/K,OUTPUT/K,TO/K */
struct RigControlArguments
{
    const char *rca_Mode;                       /* the AudioID, hex with 0x */
    const char *rca_Values[RIG_CONTROLS];       /* per control in RigControls' order, its value as text, or NULL */
    const char *rca_To;                         /* the file the dump goes to */
};

/* OPENS' arguments: MODE/A,RATE/N,COUNT/N */
struct RigOpensArguments
{
    const char *roa_Mode;       /* the AudioID, hex with 0x */
    LONG *roa_Rate;             /* the mix rate, Hz */
    LONG *roa_Count;            /* how many opens */
};

/* HELD's arguments: MODE/A,UNIT/N/A,WAIT/N,TO/K */
struct RigHeldArguments
{
    const char *rha_Mode;       /* the AudioID, hex with 0x */
    LONG *rha_Unit;             /* the unit the user takes away */
    LONG *rha_Wait;             /* s to wait for it to go, and as long to come back */
    const char *rha_To;         /* the file the dump goes to */
};

RIG_ARGUMENTS_FIT(struct RigPlayArguments);
RIG_ARGUMENTS_FIT(struct RigControlArguments);
RIG_ARGUMENTS_FIT(struct RigOpensArguments);
RIG_ARGUMENTS_FIT(struct RigHeldArguments);

/* One of AHI's five hardware controls (ahi_sub autodoc), as CONTROL names it */
struct RigControlTag
{
    const char *rct_Key;        /* CONTROL's result key, and its argument's name in lower case */
    Tag rct_Set;                /* AHI_ControlAudioA()'s tag that sets it */
    Tag rct_Query;              /* and the one that asks for it */
};

static const struct RigControlTag RigControls[RIG_CONTROLS] =
{
    { "volume", AHIC_OutputVolume, AHIC_OutputVolume_Query },
    { "gain", AHIC_InputGain, AHIC_InputGain_Query },
    { "monitor", AHIC_MonitorVolume, AHIC_MonitorVolume_Query },
    { "input", AHIC_Input, AHIC_Input_Query },
    { "output", AHIC_Output, AHIC_Output_Query },
};

/* One number MODES reports about a mode */
struct RigModeNumber
{
    const char *rmn_Key;        /* the field's name in the key "mode.<n>.<field>" */
    LONG rmn_Value;             /* the value */
};

/* One text MODES reports about a mode */
struct RigModeText
{
    const char *rmt_Key;        /* the field's name in the key "mode.<n>.<field>" */
    const char *rmt_Text;       /* the text */
};

/**
 * rigModeKey() - Make a key "mode.<n>.<field>" for a mode's line.
 * @index: the mode's number in the list.
 * @field: the field.
 * @key: the key, RIG_KEY bytes.
 */
static void rigModeKey(LONG index, const char *field, char *key)
{
    IPTR line[] = { (IPTR) index, (IPTR) field };

    RawDoFmt((STRPTR) "mode.%ld.%s", line, NULL, key);
}

/**
 * rigMode() - Write one mode's lines: its ID and what AHI's database says.
 * @AHIBase: ahi.device.
 * @index: the mode's number in the list.
 * @id: its AudioID.
 */
static void rigMode(struct Library *AHIBase, LONG index, ULONG id)
{
    char name[RIG_NAME] = "";
    char author[RIG_NAME] = "";
    char copyright[RIG_NAME] = "";
    char version[RIG_NAME] = "";
    char key[RIG_KEY];
    IPTR stereo = FALSE;
    IPTR hifi = FALSE;
    IPTR record = FALSE;
    IPTR duplex = FALSE;
    IPTR multichannel = FALSE;
    IPTR lowest = 0;
    IPTR highest = 0;
    struct TagItem query[] =
    {
        { AHIDB_BufferLen, sizeof(name) },
        { AHIDB_Name, (IPTR) name },
        { AHIDB_Author, (IPTR) author },
        { AHIDB_Copyright, (IPTR) copyright },
        { AHIDB_Version, (IPTR) version },
        { AHIDB_Stereo, (IPTR) &stereo },
        { AHIDB_HiFi, (IPTR) &hifi },
        { AHIDB_Record, (IPTR) &record },
        { AHIDB_FullDuplex, (IPTR) &duplex },
        { AHIDB_MultiChannel, (IPTR) &multichannel },
        { AHIDB_MinOutputVolume, (IPTR) &lowest },
        { AHIDB_MaxOutputVolume, (IPTR) &highest },
        { TAG_END, 0 }
    };
    BOOL known = AHI_GetAudioAttrsA(id, NULL, query);
    const struct RigModeNumber numbers[] =
    {
        { "id", (LONG) id }, { "known", known }, { "stereo", (LONG) stereo }, { "hifi", (LONG) hifi },
        { "record", (LONG) record }, { "duplex", (LONG) duplex }, { "multichannel", (LONG) multichannel },
        { "minvolume", (LONG) lowest }, { "maxvolume", (LONG) highest }
    };
    const struct RigModeText texts[] =
    {
        { "name", name }, { "author", author }, { "copyright", copyright }, { "version", version }
    };

    for(ULONG i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++)
    {
        rigModeKey(index, numbers[i].rmn_Key, key);
        rigNumber(key, numbers[i].rmn_Value);
    }
    for(ULONG i = 0; i < sizeof(texts) / sizeof(texts[0]); i++)
    {
        rigModeKey(index, texts[i].rmt_Key, key);
        rigText(key, texts[i].rmt_Text);
    }
}

/**
 * rigModes() - MODES: list AHI's modes that are the class's.
 * @open: ahi.device.
 * @arguments: none.
 *
 * Return: PASS.
 */
LONG rigModes(const struct RigOpen *open, const void *arguments)
{
    struct Library *AHIBase = open->ro_AHI;
    LONG count = 0;

    (void) arguments;
    for(ULONG id = AHI_NextAudioID(AHI_INVALID_ID); id != AHI_INVALID_ID; id = AHI_NextAudioID(id))
    {
        if(rigClassMode(id))
        {
            rigMode(AHIBase, count++, id);
        }
    }
    rigNumber("modes", count);
    return RIG_PASS;
}

/**
 * rigMixRate() - Ask AHI the mix rate it gave an audio control, and report
 * it: the rate the sounds are made for and played at, so a tone has its
 * frequency and a click its period whatever rate AHI picked.
 * @AHIBase: ahi.device.
 * @control: the audio control.
 * @asked: the rate asked for.
 *
 * Return: the rate, Hz; @asked when AHI gives none.
 */
ULONG rigMixRate(struct Library *AHIBase, struct AHIAudioCtrl *control, ULONG asked)
{
    ULONG mixed = 0;
    struct TagItem query[] = { { AHIC_MixFreq_Query, (IPTR) &mixed }, { TAG_END, 0 } };

    AHI_ControlAudioA(control, query);
    rigNumber("rate", (LONG) mixed);
    return mixed ? mixed : asked;
}

/**
 * rigHolding() - Hold a playing mode as long as asked: for the seconds, or
 * until the unit's binding dies (the user unplugged it) and then a while
 * into silence.
 * @play: what plays, and how long.
 */
static void rigHolding(const struct RigPlay *play)
{
    if(play->rp_Unit == RIG_FOR_SECONDS)
    {
        Delay(play->rp_Seconds * RIG_TICKS);
        return;
    }
    LONG gone = rigWaitState(play->rp_Class, (ULONG) play->rp_Unit, RIG_UNIT_DYING, play->rp_Ticks);

    rigNumber("gone_ticks", gone);
    Delay((gone >= 0) ? RIG_HELD_SILENCE * RIG_TICKS : 0);
}

/**
 * rigChurning() - Set the playing channel's volume over and over for the
 * seconds asked, as a busy player changes its channels: AHI brackets each
 * change with the driver's Disable and Enable (design §9.7).
 * @AHIBase: ahi.device.
 * @control: the audio control, playing on channel 0.
 * @seconds: how long.
 *
 * Return: the changes made.
 */
static ULONG rigChurning(struct Library *AHIBase, struct AHIAudioCtrl *control, ULONG seconds)
{
    struct DateStamp start;
    ULONG changes = 0;

    DateStamp(&start);
    while(rigTicksSince(&start) < seconds * RIG_TICKS)
    {
        for(ULONG i = 0; i < RIG_CHURN_BATCH; i++)
        {
            AHI_SetVol(0, RIG_HALF_VOLUME, RIG_CENTRE, control, AHISF_IMM);
        }
        changes += RIG_CHURN_BATCH;
    }
    return changes;
}

/**
 * rigPlaying() - Play a loaded sound on an allocated audio control for the
 * time asked, and take the dump of the mode's unit before it stops.
 * @AHIBase: ahi.device.
 * @control: the audio control, its sound 0 loaded.
 * @rate: the mix rate.
 * @play: what plays, and how long.
 *
 * Return: the dump's length, or a negative code when playback didn't start
 * or the dump wasn't written.
 */
static LONG rigPlaying(struct Library *AHIBase, struct AHIAudioCtrl *control, ULONG rate, const struct RigPlay *play)
{
    struct TagItem start[] = { { AHIC_Play, TRUE }, { TAG_END, 0 } };
    struct TagItem stop[] = { { AHIC_Play, FALSE }, { TAG_END, 0 } };
    struct TagItem channel[] =
    {
        { AHIP_BeginChannel, 0 }, { AHIP_Freq, rate }, { AHIP_Vol, RIG_HALF_VOLUME }, { AHIP_Pan, RIG_CENTRE },
        { AHIP_Sound, 0 }, { AHIP_EndChannel, 0 }, { TAG_END, 0 }
    };

    if(AHI_ControlAudioA(control, start))
    {
        return -1;
    }
    AHI_PlayA(control, channel);
    if(play->rp_Churn)
    {
        rigNumber("churned", (LONG) rigChurning(AHIBase, control, play->rp_Seconds));
    }
    else
    {
        rigHolding(play);
    }
    LONG length = rigDumpWrite(play->rp_Class, rigModeUnit(play->rp_Mode), 0, play->rp_Dump);

    AHI_ControlAudioA(control, stop);
    return length;
}

/**
 * rigPlayOn() - Allocate an audio control on a mode, make the tone at the
 * mix rate AHI gave and load it, play.
 * @AHIBase: ahi.device.
 * @play: what plays, and how long.
 *
 * Return: PASS when it played and the dump was taken.
 */
static LONG rigPlayOn(struct Library *AHIBase, const struct RigPlay *play)
{
    struct TagItem tags[] =
    {
        { AHIA_AudioID, play->rp_Mode }, { AHIA_MixFreq, play->rp_Rate }, { AHIA_Channels, 1 }, { AHIA_Sounds, 1 },
        { TAG_END, 0 }
    };
    struct AHIAudioCtrl *control = AHI_AllocAudioA(tags);
    LONG length = -1;

    rigNumber("allocated", control ? 1 : 0);
    ULONG rate = control ? rigMixRate(AHIBase, control, play->rp_Rate) : 0;
    WORD *samples = control ? rigTone(rate, play->rp_Tone) : NULL;
    struct AHISampleInfo sample = { .ahisi_Type = AHIST_M16S, .ahisi_Address = samples, .ahisi_Length = rate };

    if(samples && !AHI_LoadSound(0, AHIST_SAMPLE, &sample, control))
    {
        length = rigPlaying(AHIBase, control, rate, play);
    }
    rigNumber("dumped", length);
    if(control)
    {
        AHI_FreeAudio(control);
    }
    FreeVec(samples);
    return (length > 0) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigPlay() - PLAY: a tone through AHI's low-level API (test-strategy §9).
 * @open: ahi.device and the class.
 * @arguments: struct RigPlayArguments.
 *
 * Return: PASS when it played and the dump was taken while it did.
 */
LONG rigPlay(const struct RigOpen *open, const void *arguments)
{
    const struct RigPlayArguments *given = arguments;
    struct Task *self = FindTask(NULL);
    BYTE priority = (BYTE) rigOptional(given->rpa_Priority, self->tc_Node.ln_Pri);
    struct RigPlay play =
    {
        .rp_Class = open->ro_Class,
        .rp_Mode = rigModeArgument(given->rpa_Mode),
        .rp_Rate = (ULONG) rigOptional(given->rpa_Rate, RIG_RATE),
        .rp_Tone = (ULONG) rigOptional(given->rpa_Tone, RIG_TONE),
        .rp_Dump = given->rpa_To ? given->rpa_To : RIG_PLAY_DUMP,
        .rp_Seconds = (ULONG) rigOptional(given->rpa_Seconds, RIG_SECONDS),
        .rp_Unit = RIG_FOR_SECONDS,
        .rp_Churn = given->rpa_Churn ? TRUE : FALSE,
    };
    BYTE was = SetTaskPri(self, priority);

    rigNumber("priority", priority);
    LONG result = rigPlayOn(open->ro_AHI, &play);

    SetTaskPri(self, was);
    return result;
}

/**
 * rigControlling() - Set the controls given, then query all five and report
 * each as "<control>=<value>".
 * @AHIBase: ahi.device.
 * @control: the audio control.
 * @given: per control, its value as text (a number, hex with 0x), or NULL.
 */
static void rigControlling(struct Library *AHIBase, struct AHIAudioCtrl *control, const char *const *given)
{
    struct TagItem tags[RIG_CONTROLS + 1];
    IPTR values[RIG_CONTROLS] = { 0 };
    ULONG count = 0;

    for(ULONG i = 0; i < RIG_CONTROLS; i++)
    {
        if(given[i])
        {
            tags[count].ti_Tag = RigControls[i].rct_Set;
            tags[count++].ti_Data = rigTextNumber(given[i], 0);
        }
    }
    tags[count].ti_Tag = TAG_END;
    AHI_ControlAudioA(control, tags);
    for(ULONG i = 0; i < RIG_CONTROLS; i++)
    {
        tags[i].ti_Tag = RigControls[i].rct_Query;
        tags[i].ti_Data = (IPTR) &values[i];
    }
    tags[RIG_CONTROLS].ti_Tag = TAG_END;
    AHI_ControlAudioA(control, tags);
    for(ULONG i = 0; i < RIG_CONTROLS; i++)
    {
        rigNumber(RigControls[i].rct_Key, (LONG) values[i]);
    }
}

/**
 * rigControl() - CONTROL: AHI's five controls on a mode (test-strategy §9):
 * the given ones set through AHI_ControlAudioA(), all five queried, and the
 * dump of the mode's unit taken after.
 * @open: ahi.device and the class.
 * @arguments: struct RigControlArguments.
 *
 * Return: PASS when the mode was allocated and the dump taken.
 */
LONG rigControl(const struct RigOpen *open, const void *arguments)
{
    const struct RigControlArguments *given = arguments;
    struct Library *AHIBase = open->ro_AHI;
    ULONG mode = rigModeArgument(given->rca_Mode);
    struct TagItem tags[] =
    {
        { AHIA_AudioID, mode }, { AHIA_MixFreq, RIG_RATE }, { AHIA_Channels, 1 }, { AHIA_Sounds, 1 }, { TAG_END, 0 }
    };
    struct AHIAudioCtrl *control = AHI_AllocAudioA(tags);
    LONG length = -1;

    rigNumber("allocated", control ? 1 : 0);
    if(control)
    {
        rigControlling(AHIBase, control, given->rca_Values);
        length = rigDumpWrite(open->ro_Class, rigModeUnit(mode), 0, given->rca_To ? given->rca_To : RIG_CONTROL_DUMP);
        AHI_FreeAudio(control);
    }
    rigNumber("dumped", length);
    return (length > 0) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigOpens() - OPENS: allocate a mode's audio and free it again, as many
 * times as asked, for the memory checks (test-strategy §10).
 * @open: ahi.device.
 * @arguments: struct RigOpensArguments.
 *
 * Return: PASS when every allocation worked.
 */
LONG rigOpens(const struct RigOpen *open, const void *arguments)
{
    const struct RigOpensArguments *given = arguments;
    struct Library *AHIBase = open->ro_AHI;
    ULONG mode = rigModeArgument(given->roa_Mode);
    ULONG count = (ULONG) rigOptional(given->roa_Count, RIG_OPENS);
    struct TagItem tags[] =
    {
        { AHIA_AudioID, mode }, { AHIA_MixFreq, (ULONG) rigOptional(given->roa_Rate, RIG_RATE) }, { AHIA_Channels, 1 },
        { AHIA_Sounds, 1 }, { TAG_END, 0 }
    };
    ULONG opened = 0;

    for(ULONG i = 0; i < count; i++)
    {
        struct AHIAudioCtrl *control = AHI_AllocAudioA(tags);

        opened += control ? 1 : 0;
        if(control)
        {
            AHI_FreeAudio(control);
        }
    }
    rigNumber("count", (LONG) count);
    rigNumber("opened", (LONG) opened);
    return (opened == count) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigHeld() - HELD: a program holding a mode while the user takes the device
 * away (the hands tier): play until the unit's binding dies, on into silence
 * a while, the dump taken then; free the audio, so the release ends, and
 * wait for the unit to be bound again. It waits as long as the user takes.
 * @open: ahi.device and the class.
 * @arguments: struct RigHeldArguments.
 *
 * Return: PASS when the unit went while playing, the dump was taken, and it
 * came back.
 */
LONG rigHeld(const struct RigOpen *open, const void *arguments)
{
    const struct RigHeldArguments *given = arguments;
    ULONG ticks = (ULONG) rigOptional(given->rha_Wait, RIG_UNPLUG_WAIT) * RIG_TICKS;
    struct RigPlay play =
    {
        .rp_Class = open->ro_Class,
        .rp_Mode = rigModeArgument(given->rha_Mode),
        .rp_Rate = RIG_RATE,
        .rp_Tone = RIG_TONE,
        .rp_Dump = given->rha_To ? given->rha_To : RIG_PLAY_DUMP,
        .rp_Unit = *given->rha_Unit,
        .rp_Ticks = ticks,
    };
    LONG played = rigPlayOn(open->ro_AHI, &play);
    LONG back = (played == RIG_PASS) ? rigWaitState(open->ro_Class, (ULONG) play.rp_Unit, RIG_UNIT_READY, ticks) : -1;

    rigNumber("back_ticks", back);
    return (back >= 0) ? RIG_PASS : RIG_FAIL;
}
