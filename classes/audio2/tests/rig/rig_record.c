/*
 *----------------------------------------------------------------------------
 *              USBAudio2Test: recording through AHI
 *----------------------------------------------------------------------------
 * RECORD and DUPLEX. AHI hands a recording to a program through its sampler
 * hook (AHIA_RecordFunc), one block at a time in the mix context, where no
 * DOS call may run: the hook copies the blocks into memory, and the file is
 * written after the recording stopped. DUPLEX plays one of the test signals
 * (rig_signal.c) on the same audio control while it records, which the
 * loopback tier's cable brings back to the inputs. Both read their
 * arguments into a struct RigTake, and one body records it.
 */

#include <exec/memory.h>
#include <utility/hooks.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/ahi.h>
#include <proto/utility.h>

#include "rig.h"

#define RIG_RECORD_DUMP  "RAM:uac2/record.dump"
#define RIG_RECORD_FILE  "RAM:uac2/record.raw"
#define RIG_FRAME_BYTES  4                  /* AHI records 16-bit stereo */
#define RIG_FRAME_WORDS  2                  /* a frame's samples */
#define RIG_DISCARD      "NIL:"             /* a recording's FILE that keeps nothing */

/* What the sampler hook keeps: AHI's record blocks, one after another */
struct RigRecorder
{
    struct Hook rr_Hook;        /* the sampler hook; h_Data the recorder */
    WORD *rr_Buffer;            /* the frames, 16-bit stereo; NULL when discarding */
    ULONG rr_Room;              /* frames the buffer holds */
    ULONG rr_Frames;            /* frames kept, or counted when discarding */
    ULONG rr_Blocks;            /* blocks AHI handed over */
    ULONG rr_Lost;              /* frames past the room */
    BOOL rr_Discard;            /* FILE=NIL:: count the frames, keep none (the soak's hours) */
};

/* A recording: what RECORD and DUPLEX read from their arguments */
struct RigTake
{
    struct Library *rt_Class;   /* usbaudio2.usbclass, opened: its dump */
    ULONG rt_Mode;              /* the AudioID */
    ULONG rt_Rate;              /* the mix rate asked for, Hz */
    ULONG rt_Seconds;           /* how long it records */
    ULONG rt_Tone;              /* the tone, Hz; 0: nothing plays */
    ULONG rt_Input;             /* AHI's input: an index into the mode's inputs */
    ULONG rt_Signal;            /* RIGS_* */
    ULONG rt_Late;              /* s the signal plays before the recording starts */
    const char *rt_File;        /* the file the recording goes to; NIL: keeps none */
    const char *rt_Dump;        /* the file the class's dump goes to */
};

/* RECORD's arguments: MODE/A,RATE/N,SECONDS/N,INPUT/N,FILE/K,TO/K */
struct RigRecordArguments
{
    const char *rra_Mode;       /* the AudioID, hex with 0x */
    LONG *rra_Rate;             /* the mix rate, Hz */
    LONG *rra_Seconds;          /* how long it records */
    LONG *rra_Input;            /* AHI's input */
    const char *rra_File;       /* the file the recording goes to */
    const char *rra_To;         /* the file the dump goes to */
};

/* DUPLEX's arguments: MODE/A,RATE/N,SECONDS/N,TONE/N,INPUT/N,FILE/K,TO/K,SIGNAL/K,LATE/N */
struct RigDuplexArguments
{
    const char *rxa_Mode;       /* the AudioID, hex with 0x */
    LONG *rxa_Rate;             /* the mix rate, Hz */
    LONG *rxa_Seconds;          /* how long it records */
    LONG *rxa_Tone;             /* the tone, Hz */
    LONG *rxa_Input;            /* AHI's input */
    const char *rxa_File;       /* the file the recording goes to */
    const char *rxa_To;         /* the file the dump goes to */
    const char *rxa_Signal;     /* what plays: TONE, PAIR, CLICK or LEVELS */
    LONG *rxa_Late;             /* s the signal plays before the recording starts */
};

RIG_ARGUMENTS_FIT(struct RigRecordArguments);
RIG_ARGUMENTS_FIT(struct RigDuplexArguments);

/**
 * rigSampler() - AHI's sampler hook, in the mix context: keep the block (no
 * DOS here; the file is written after the recording).
 * @hook: the hook: h_Data the recorder.
 * @control: the audio control, unused.
 * @message: the block, 16-bit stereo.
 *
 * Return: 0.
 */
static ULONG rigSampler(struct Hook *hook asm("a0"), struct AHIAudioCtrl *control asm("a2"),
                        struct AHIRecordMessage *message asm("a1"))
{
    struct RigRecorder *recorder = hook->h_Data;
    ULONG frames = message->ahirm_Length;
    ULONG room = recorder->rr_Discard ? frames : recorder->rr_Room - recorder->rr_Frames;
    ULONG kept = (frames < room) ? frames : room;

    (void) control;
    if(!recorder->rr_Discard)
    {
        CopyMem(message->ahirm_Buffer, recorder->rr_Buffer + RIG_FRAME_WORDS * recorder->rr_Frames,
                kept * RIG_FRAME_BYTES);
    }
    recorder->rr_Frames += kept;
    recorder->rr_Lost += frames - kept;
    recorder->rr_Blocks++;
    return 0;
}

/**
 * rigRecordSave() - Write what was recorded to a file and report it; a
 * discarding recorder writes nothing.
 * @recorder: the recorder.
 * @file: the file.
 *
 * Return: TRUE when it was written.
 */
static BOOL rigRecordSave(const struct RigRecorder *recorder, const char *file)
{
    BPTR handle = recorder->rr_Discard ? 0 : Open((STRPTR) file, MODE_NEWFILE);
    LONG bytes = (LONG) (recorder->rr_Frames * RIG_FRAME_BYTES);
    BOOL saved = recorder->rr_Discard || (handle && (Write(handle, recorder->rr_Buffer, bytes) == bytes));

    if(handle)
    {
        Close(handle);
    }
    rigNumber("blocks", (LONG) recorder->rr_Blocks);
    rigNumber("frames", (LONG) recorder->rr_Frames);
    rigNumber("lost", (LONG) recorder->rr_Lost);
    rigNumber("saved", saved ? 1 : 0);
    return saved;
}

/**
 * rigLoadSounds() - Make and load the sounds a take's signal plays, at the
 * mix rate.
 * @AHIBase: ahi.device.
 * @control: the audio control.
 * @take: the take; a tone of 0 plays nothing.
 * @rate: the mix rate.
 * @samples: where the samples go, for FreeVec() after the take.
 *
 * Return: TRUE when every sound loaded.
 */
static BOOL rigLoadSounds(struct Library *AHIBase, struct AHIAudioCtrl *control, const struct RigTake *take,
                          ULONG rate, WORD **samples)
{
    ULONG sounds = take->rt_Tone ? RigSignals[take->rt_Signal].rs_Sounds : 0;
    BOOL loaded = TRUE;

    for(ULONG i = 0; i < sounds; i++)
    {
        BOOL click = !i && (take->rt_Signal == RIGS_CLICK);

        samples[i] = click ? rigClick(rate) : rigTone(rate, i ? rigPartner(take->rt_Tone) : take->rt_Tone);
        struct AHISampleInfo sample = { .ahisi_Type = AHIST_M16S, .ahisi_Address = samples[i], .ahisi_Length = rate };

        loaded = loaded && samples[i] && !AHI_LoadSound((UWORD) i, AHIST_SAMPLE, &sample, control);
    }
    return loaded;
}

/**
 * rigChannels() - Set the signal's channels going before the take starts,
 * so its first mixed frame is each sound's first: a click then plays at a
 * known frame.
 * @AHIBase: ahi.device.
 * @control: the audio control, its sounds loaded.
 * @take: the take.
 * @rate: the mix rate.
 */
static void rigChannels(struct Library *AHIBase, struct AHIAudioCtrl *control, const struct RigTake *take, ULONG rate)
{
    const struct RigSignal *signal = &RigSignals[take->rt_Signal];
    ULONG sounds = take->rt_Tone ? signal->rs_Sounds : 0;

    for(ULONG i = 0; i < sounds; i++)
    {
        struct TagItem channel[] =
        {
            { AHIP_BeginChannel, i }, { AHIP_Freq, rate }, { AHIP_Vol, signal->rs_Volume },
            { AHIP_Pan, i ? RIG_RIGHT : signal->rs_Pan }, { AHIP_Sound, i }, { AHIP_EndChannel, 0 }, { TAG_END, 0 }
        };

        AHI_PlayA(control, channel);
    }
}

/**
 * rigLevels() - LEVELS: step AHI's output volume through RigLevels in equal
 * parts of the time, each step's first recorded frame reported and the
 * frame after the last, and put it back to 0 dB after.
 * @AHIBase: ahi.device.
 * @control: the audio control, playing and recording.
 * @take: the take.
 * @recorder: the recorder, for its frame count.
 */
static void rigLevels(struct Library *AHIBase, struct AHIAudioCtrl *control, const struct RigTake *take,
                      const struct RigRecorder *recorder)
{
    ULONG ticks = take->rt_Seconds * RIG_TICKS / RIG_LEVELS;
    struct TagItem level[] = { { AHIC_OutputVolume, 0 }, { TAG_END, 0 } };

    for(ULONG i = 0; i < RIG_LEVELS; i++)
    {
        level[0].ti_Data = RigLevels[i];
        AHI_ControlAudioA(control, level);
        rigIndexed("step", i, (LONG) recorder->rr_Frames);
        Delay(ticks);
    }
    rigIndexed("step", RIG_LEVELS, (LONG) recorder->rr_Frames);
    level[0].ti_Data = RIG_FULL_VOLUME;
    AHI_ControlAudioA(control, level);
}

/**
 * rigPlayFirst() - Play the signal alone for the take's late start, so the
 * recording starts on a running stream.
 * @AHIBase: ahi.device.
 * @control: the audio control, its sounds loaded.
 * @take: the take.
 *
 * Return: FALSE if AHI refused to play.
 */
static BOOL rigPlayFirst(struct Library *AHIBase, struct AHIAudioCtrl *control, const struct RigTake *take)
{
    struct TagItem play[] = { { AHIC_Play, TRUE }, { TAG_END, 0 } };

    if(!take->rt_Tone || !take->rt_Late)
    {
        return TRUE;
    }
    if(AHI_ControlAudioA(control, play))
    {
        return FALSE;
    }
    Delay(take->rt_Late * RIG_TICKS);
    return TRUE;
}

/**
 * rigRecording() - Record for the time asked, the signal playing when there
 * is a tone (alone first for a late start), and take the dump of the mode's
 * unit before it stops.
 * @AHIBase: ahi.device.
 * @control: the audio control; its sounds loaded when it plays.
 * @rate: the mix rate.
 * @take: the take.
 * @recorder: the recorder.
 *
 * Return: the dump's length, or a negative code when it didn't start.
 */
static LONG rigRecording(struct Library *AHIBase, struct AHIAudioCtrl *control, ULONG rate, const struct RigTake *take,
                         const struct RigRecorder *recorder)
{
    struct TagItem start[] = { { AHIC_Input, take->rt_Input }, { AHIC_Record, TRUE },
                               { AHIC_Play, take->rt_Tone ? TRUE : FALSE }, { TAG_END, 0 } };
    struct TagItem stop[] = { { AHIC_Record, FALSE }, { AHIC_Play, FALSE }, { TAG_END, 0 } };

    rigChannels(AHIBase, control, take, rate);
    if(!rigPlayFirst(AHIBase, control, take) || AHI_ControlAudioA(control, start))
    {
        return -1;
    }
    if(take->rt_Tone && (take->rt_Signal == RIGS_LEVELS))
    {
        rigLevels(AHIBase, control, take, recorder);
    }
    else
    {
        Delay(take->rt_Seconds * RIG_TICKS);
    }
    LONG length = rigDumpWrite(take->rt_Class, rigModeUnit(take->rt_Mode), 0, take->rt_Dump);

    AHI_ControlAudioA(control, stop);
    return length;
}

/**
 * rigRecorderInit() - Give a recorder its buffer: room for the frames the
 * take gives, or none when the file is NIL:, which counts the frames only.
 * @recorder: the recorder.
 * @room: frames the take gives, and one second more.
 * @file: where the recording goes.
 *
 * Return: TRUE when it can record.
 */
static BOOL rigRecorderInit(struct RigRecorder *recorder, ULONG room, const char *file)
{
    recorder->rr_Discard = !Stricmp((STRPTR) file, (STRPTR) RIG_DISCARD);
    recorder->rr_Room = recorder->rr_Discard ? 0 : room;
    recorder->rr_Buffer = recorder->rr_Discard ? NULL : AllocVec(room * RIG_FRAME_BYTES, MEMF_PUBLIC | MEMF_CLEAR);
    return recorder->rr_Discard || recorder->rr_Buffer;
}

/**
 * rigRecordOn() - Allocate an audio control on a mode with the sampler
 * hook; at the mix rate AHI gave, give the recorder its room and make the
 * signal's sounds when it plays; record.
 * @AHIBase: ahi.device.
 * @recorder: the recorder, its hook set.
 * @take: the take.
 *
 * Return: the dump's length, or a negative code.
 */
static LONG rigRecordOn(struct Library *AHIBase, struct RigRecorder *recorder, const struct RigTake *take)
{
    ULONG sounds = RigSignals[take->rt_Signal].rs_Sounds;
    struct TagItem tags[] =
    {
        { AHIA_AudioID, take->rt_Mode }, { AHIA_MixFreq, take->rt_Rate }, { AHIA_Channels, sounds },
        { AHIA_Sounds, sounds }, { AHIA_RecordFunc, (IPTR) &recorder->rr_Hook }, { TAG_END, 0 }
    };
    struct AHIAudioCtrl *control = AHI_AllocAudioA(tags);
    WORD *samples[RIG_SOUNDS] = { NULL, NULL };
    LONG length = -1;

    rigNumber("allocated", control ? 1 : 0);
    ULONG rate = control ? rigMixRate(AHIBase, control, take->rt_Rate) : 0;

    if(control && rigRecorderInit(recorder, rate * (take->rt_Seconds + 1), take->rt_File) &&
       rigLoadSounds(AHIBase, control, take, rate, samples))
    {
        rigNumber("expected", (LONG) (rate * take->rt_Seconds));
        length = rigRecording(AHIBase, control, rate, take, recorder);
    }
    if(control)
    {
        AHI_FreeAudio(control);
    }
    for(ULONG i = 0; i < RIG_SOUNDS; i++)
    {
        FreeVec(samples[i]);
    }
    return length;
}

/**
 * rigTakeReport() - Report what a take plays: the signal, the tone and, for
 * PAIR, its partner.
 * @take: the take.
 */
static void rigTakeReport(const struct RigTake *take)
{
    rigText("signal", RigSignals[take->rt_Signal].rs_Name);
    rigNumber("tone", (LONG) take->rt_Tone);
    rigNumber("late", (LONG) take->rt_Late);
    if(take->rt_Tone && (take->rt_Signal == RIGS_PAIR))
    {
        rigNumber("partner", (LONG) rigPartner(take->rt_Tone));
    }
}

/**
 * rigTake() - Record a take, save it and report it: RECORD's and DUPLEX's
 * body.
 * @AHIBase: ahi.device.
 * @take: the take.
 *
 * Return: PASS when it recorded, the file was written and the dump taken.
 */
static LONG rigTake(struct Library *AHIBase, const struct RigTake *take)
{
    struct RigRecorder recorder = { .rr_Hook = { .h_Entry = (HOOKFUNC) rigSampler } };

    recorder.rr_Hook.h_Data = &recorder;
    rigTakeReport(take);
    LONG length = rigRecordOn(AHIBase, &recorder, take);
    BOOL saved = (length > 0) && rigRecordSave(&recorder, take->rt_File);

    rigNumber("dumped", length);
    FreeVec(recorder.rr_Buffer);
    return saved ? RIG_PASS : RIG_FAIL;
}

/**
 * rigRecord() - RECORD: a recording through AHI's low-level API, nothing
 * playing (test-strategy §9).
 * @open: ahi.device and the class.
 * @arguments: struct RigRecordArguments.
 *
 * Return: PASS when it recorded and the file and dump were written.
 */
LONG rigRecord(const struct RigOpen *open, const void *arguments)
{
    const struct RigRecordArguments *given = arguments;
    const struct RigTake take =
    {
        .rt_Class = open->ro_Class,
        .rt_Mode = rigModeArgument(given->rra_Mode),
        .rt_Rate = (ULONG) rigOptional(given->rra_Rate, RIG_RATE),
        .rt_Seconds = (ULONG) rigOptional(given->rra_Seconds, RIG_SECONDS),
        .rt_Input = (ULONG) rigOptional(given->rra_Input, 0),
        .rt_Signal = RIGS_TONE,
        .rt_File = given->rra_File ? given->rra_File : RIG_RECORD_FILE,
        .rt_Dump = given->rra_To ? given->rra_To : RIG_RECORD_DUMP,
    };

    return rigTake(open->ro_AHI, &take);
}

/**
 * rigDuplex() - DUPLEX: RECORD while a signal plays (test-strategy §9): the
 * tone, a tone per channel, a click a second, or the tone with AHI's output
 * volume stepped.
 * @open: ahi.device and the class.
 * @arguments: struct RigDuplexArguments.
 *
 * Return: PASS when it recorded and the file and dump were written; USAGE
 * when SIGNAL names no signal.
 */
LONG rigDuplex(const struct RigOpen *open, const void *arguments)
{
    const struct RigDuplexArguments *given = arguments;
    const struct RigTake take =
    {
        .rt_Class = open->ro_Class,
        .rt_Mode = rigModeArgument(given->rxa_Mode),
        .rt_Rate = (ULONG) rigOptional(given->rxa_Rate, RIG_RATE),
        .rt_Seconds = (ULONG) rigOptional(given->rxa_Seconds, RIG_SECONDS),
        .rt_Tone = (ULONG) rigOptional(given->rxa_Tone, RIG_TONE),
        .rt_Input = (ULONG) rigOptional(given->rxa_Input, 0),
        .rt_Signal = rigSignalArgument(given->rxa_Signal),
        .rt_Late = (ULONG) rigOptional(given->rxa_Late, 0),
        .rt_File = given->rxa_File ? given->rxa_File : RIG_RECORD_FILE,
        .rt_Dump = given->rxa_To ? given->rxa_To : RIG_RECORD_DUMP,
    };

    return (take.rt_Signal == RIGS_COUNT) ? RIG_USAGE : rigTake(open->ro_AHI, &take);
}
