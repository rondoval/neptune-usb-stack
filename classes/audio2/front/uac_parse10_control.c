/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 parser's AudioControl interface
 *----------------------------------------------------------------------------
 * Pure (design §4.3): reads the part of a USB Audio 1.0 device's descriptors
 * that says what the device is made of, as opposed to how it streams.
 *
 * Terms:
 *  - function: one audio device as the class drives it. A USB device may hold
 *    other things beside it, or several audio functions.
 *  - AudioControl interface: the function's interface that describes its
 *    insides and takes requests for its controls. The other interfaces,
 *    AudioStreaming, carry the audio (uac_parse_stream.c).
 *  - header: the first class-specific descriptor of the AudioControl
 *    interface. In 1.0 it lists the numbers of the function's streaming
 *    interfaces, its "audio interface collection"; they need not be
 *    consecutive. 2.0 uses an interface association instead.
 *  - control: a setting of an entity, such as a volume. 1.0 gives one bit
 *    per control: present or not. A present control can be read and written.
 *
 * These are 1.0's steps of the shared sweeps (uac_parse_control.c):
 *  - uacParseScope10(): find the AudioControl interface and the interfaces
 *    of the function, by its header's list (behaviour §1);
 *  - uacParseHeader10(): read the header;
 *  - uacAddControlRows10(): turn a feature unit's bits and a selector's pins
 *    into control rows (behaviour §10).
 *
 * All of it runs twice, first to count and then to fill the model
 * (uac_parse_build.c), so every decision here has to come out the same in
 * both passes.
 */

#include "common/cls_count.h"
#include "front/uac_parse10_internal.h"

#define UAC_NO_INTERFACE  (-1L)

/* What the scope search knows while it walks the configuration */
struct UacScope10
{
    UBYTE us_Listed[UAC_INTERFACE_SET_BYTES];  /* interfaces a valid header of the configuration lists */
    UBYTE us_Streams[UAC_INTERFACE_SET_BYTES]; /* the configuration's Audio-class AudioStreaming interfaces */
    UBYTE us_Later[UAC_INTERFACE_SET_BYTES];   /* its Audio-class interfaces of a later version of the specification */
    LONG us_Current;                       /* the AudioControl interface the walk is inside; UAC_NO_INTERFACE: none */
    LONG us_First;                         /* the configuration's first AudioControl interface; UAC_NO_INTERFACE:
                                              none yet */
    BOOL us_Taken;                         /* the bound interface's header has given its list */
};

/* A feature unit's control bits, D0 to D9, as control kinds (ADC 1.0
   Table 4-7) */
static const enum UacControlKind FeatureKinds[ADC1_FEATURE_CONTROLS] =
{
    UACC_MUTE, UACC_VOLUME, UACC_BASS, UACC_MID, UACC_TREBLE, UACC_GRAPHIC_EQ, UACC_AGC, UACC_DELAY,
    UACC_BASS_BOOST, UACC_LOUDNESS
};

/**
 * uacHeader10() - Read a descriptor as a valid AudioControl header (ADC 1.0
 * Table 4-2; behaviour §1).
 * @walk: a walk standing on any descriptor.
 *
 * A header is valid when it holds its fixed part, lists at least one
 * interface, and is as long as its list.
 *
 * Return: the header, or NULL if the descriptor is none or an invalid one.
 */
static const struct Adc1AcHeaderDesc *uacHeader10(const struct ClsDescWalk *walk)
{
    const struct Adc1AcHeaderDesc *header = (const struct Adc1AcHeaderDesc *) walk->cdw_Desc;

    if((walk->cdw_Type != ADC_CS_INTERFACE) || (walk->cdw_Subtype != ADC_AC_HEADER) ||
       (walk->cdw_Length < sizeof(*header)))
    {
        return NULL;
    }
    return (header->bInCollection && (walk->cdw_Length >= sizeof(*header) + header->bInCollection)) ? header : NULL;
}

/**
 * uacScopeNoteLater10() - Note an Audio-class interface with the protocol
 * code of a later version of the specification, ADC 2.0 or 3.0.
 * @scope: what the search knows; us_Later gains the interface.
 * @interface: the interface descriptor.
 */
static void uacScopeNoteLater10(struct UacScope10 *scope, const struct Usb2InterfaceDesc *interface)
{
    BOOL later = (interface->bInterfaceProtocol == ADC_PROTOCOL_20) ||
                 (interface->bInterfaceProtocol == ADC_PROTOCOL_30);

    if(later && (interface->bInterfaceClass == AUDIO_CLASSCODE))
    {
        clsBitSet(scope->us_Later, interface->bInterfaceNumber);
    }
}

/**
 * uacScopeInterface10() - Note an interface descriptor the scope search
 * walks over.
 * @build: the pass, for the bound interface's number.
 * @scope: what the search knows.
 * @interface: the interface descriptor.
 *
 * An AudioControl interface, at its alternate 0, becomes the one the walk is
 * inside: a header that follows is its header. The bound interface counts
 * whatever its class, since the user can force the binding. An Audio-class
 * AudioStreaming interface is noted as one of the configuration's streams.
 */
static void uacScopeInterface10(const struct UacBuild *build, struct UacScope10 *scope,
                                const struct Usb2InterfaceDesc *interface)
{
    BOOL audio = interface->bInterfaceClass == AUDIO_CLASSCODE;
    BOOL bound = interface->bInterfaceNumber == build->ub_Set->uds_ControlInterface;

    scope->us_Current = UAC_NO_INTERFACE;
    if((interface->bInterfaceSubClass == ADC_SUBCLASS_AUDIOCONTROL) && !interface->bAlternateSetting &&
       (audio || bound))
    {
        scope->us_Current = interface->bInterfaceNumber;
        scope->us_First = (scope->us_First == UAC_NO_INTERFACE) ? scope->us_Current : scope->us_First;
    }
    else if(audio && (interface->bInterfaceSubClass == ADC_SUBCLASS_STREAMING))
    {
        clsBitSet(scope->us_Streams, interface->bInterfaceNumber);
    }
}

/**
 * uacScopeHeader10() - Take the list of a valid header the scope search
 * walks over.
 * @build: the pass; ub_Scope gains the list if the header is the bound
 * interface's first valid one.
 * @scope: what the search knows.
 * @header: the header, inside an AudioControl interface.
 *
 * Every interface a header lists is noted, whoever's header it is, so that
 * the streams no header lists can be told afterwards.
 */
static void uacScopeHeader10(struct UacBuild *build, struct UacScope10 *scope, const struct Adc1AcHeaderDesc *header)
{
    const UBYTE *numbers = (const UBYTE *) (header + 1);
    BOOL own = (scope->us_Current == build->ub_Set->uds_ControlInterface) && !scope->us_Taken;

    for(ULONG i = 0; i < header->bInCollection; i++)
    {
        clsBitSet(scope->us_Listed, numbers[i]);
        if(own)
        {
            clsBitSet(build->ub_Scope, numbers[i]);
        }
    }
    scope->us_Taken = scope->us_Taken || own;
}

/**
 * uacScopeUnlisted10() - Add the streams no header lists to the function's
 * scope (behaviour §1): they belong to the function on the configuration's
 * first AudioControl interface.
 * @build: the pass, bound to that interface.
 * @scope: what the search found.
 */
static void uacScopeUnlisted10(struct UacBuild *build, const struct UacScope10 *scope)
{
    for(ULONG number = 0; number < UAC_INTERFACE_NUMBERS; number++)
    {
        if(clsBitTest(scope->us_Streams, number) && !clsBitTest(scope->us_Listed, number))
        {
            clsBitSet(build->ub_Scope, number);
        }
    }
}

/**
 * uacScopeLater10() - Take the interfaces of a later version of the
 * specification out of the function's scope.
 * @build: the pass, ub_Scope filled.
 * @scope: what the search found.
 *
 * A device can carry a 2.0 function beside a 1.0 AudioControl interface,
 * whose header may even list the 2.0 function's streaming interface (the
 * Behringer UMC204HD's MIDI function does). Those streams are the 2.0
 * function's, and a 1.0 function left without a stream is not usable.
 */
static void uacScopeLater10(struct UacBuild *build, const struct UacScope10 *scope)
{
    for(ULONG number = 0; number < UAC_INTERFACE_NUMBERS; number++)
    {
        if(clsBitTest(scope->us_Later, number))
        {
            clsBitClear(build->ub_Scope, number);
        }
    }
}

/**
 * uacParseScope10() - The first step: work out which part of the
 * configuration is this function (behaviour §1).
 * @build: the pass.
 *
 * Walks all the descriptors once, looking for the bound AudioControl
 * interface and every AudioControl header. The function's interfaces are:
 *  - those the bound interface's first valid header lists. Each stands on
 *    its own: the stream walk takes the ones with the AudioStreaming
 *    subclass, whatever their class, and passes over MIDIStreaming, anything
 *    else, and a number no interface has;
 *  - the streams no header of the configuration lists, if the bound
 *    interface is the configuration's first AudioControl interface;
 *  - the AudioControl interface itself;
 *  - minus the Audio-class interfaces with the protocol code of ADC 2.0 or
 *    3.0, which belong to a function of that version;
 *  - minus those a quirk says to skip.
 *
 * Without the AudioControl interface the parse ends here. A missing or
 * invalid header loses the function too, but the parse goes on so the model
 * still shows what the interface holds: the control sweep finds no version,
 * and the finished function gets the fault UACF_NO_HEADER.
 */
void uacParseScope10(struct UacBuild *build)
{
    struct UacScope10 scope = { .us_Current = UAC_NO_INTERFACE, .us_First = UAC_NO_INTERFACE };
    struct ClsDescWalk walk;
    BOOL control = FALSE;

    clsDescBegin(&walk, build->ub_Set->uds_Image, build->ub_Set->uds_ImageLength);
    while(clsDescNext(&walk))
    {
        const struct Usb2InterfaceDesc *interface = uacInterfaceAt(&walk);
        const struct Adc1AcHeaderDesc *header = uacHeader10(&walk);

        control = control || uacScopeControl(build, &walk);
        if(interface)
        {
            uacScopeInterface10(build, &scope, interface);
            uacScopeNoteLater10(&scope, interface);
        }
        else if(header && (scope.us_Current != UAC_NO_INTERFACE))
        {
            uacScopeHeader10(build, &scope, header);
        }
    }
    build->ub_Fault = control ? UACF_NONE : UACF_NO_CONTROL_INTERFACE;
    if(!control)
    {
        return;
    }
    if(scope.us_First == build->ub_Set->uds_ControlInterface)
    {
        uacScopeUnlisted10(build, &scope);
    }
    uacScopeLater10(build, &scope);
    clsBitSet(build->ub_Scope, build->ub_Set->uds_ControlInterface);
    uacScopeSkipQuirks(build);
}

/**
 * uacParseHeader10() - Read the AudioControl header (ADC 1.0 Table 4-2): the
 * version of the audio specification the function follows (bcdADC).
 * @build: the pass; ub_Version is set.
 * @walk: a walk standing on a header descriptor.
 *
 * Only the first valid header counts, the one whose list uacParseScope10()
 * took. If none is valid, ub_Version stays 0 and the finished function gets
 * the fault UACF_NO_HEADER. 1.0 has no category.
 */
void uacParseHeader10(struct UacBuild *build, const struct ClsDescWalk *walk)
{
    const struct Adc1AcHeaderDesc *header = uacHeader10(walk);

    if(header && !build->ub_Version)
    {
        build->ub_Version = uacLe16(header->bcdADC);
    }
}

/**
 * uacAddFeatureRows10() - Turn a feature unit's control bitmaps into control
 * rows (ADC 1.0 Table 4-7; behaviour §10). Does nothing for other entities,
 * which have no bitmaps noted.
 * @build: the pass.
 * @parsed: the entity, as read.
 *
 * The first bitmap is for the master, bitmap n for channel n, so the
 * bitmap's index is the row's channel. A set bit is a control that can be
 * read and written.
 *
 * A per-channel control is taken up only when channel 1 has its bit; its
 * channels are then those that have the bit. One present on later channels
 * only is left out.
 *
 * Bits D0 to D9 are defined, so only the first two bytes of a bitmap are
 * read, however wide bControlSize makes it.
 */
static void uacAddFeatureRows10(struct UacBuild *build, const struct UacParsed *parsed)
{
    ULONG width = (parsed->upd_ControlBytes < sizeof(UWORD)) ? parsed->upd_ControlBytes : sizeof(UWORD);
    ULONG first = (parsed->upd_ControlSets > 1) ? uacLe(parsed->upd_Controls + parsed->upd_ControlBytes, width) : 0;

    for(ULONG set = 0; set < parsed->upd_ControlSets; set++)
    {
        ULONG bitmap = uacLe(parsed->upd_Controls + set * parsed->upd_ControlBytes, width) & (set ? first : ~0UL);

        for(ULONG bit = 0; bit < CLS_COUNT(FeatureKinds); bit++)
        {
            struct UacControl row =
            {
                .uct_Channel = (UWORD) set,
                .uct_Entity = parsed->upd_Entity.ue_ID,
                .uct_Kind = FeatureKinds[bit],
                .uct_Access = UACA_READ | UACA_WRITE,
            };

            if((bitmap >> bit) & 1)
            {
                uacBuildControl(build, &row);
            }
        }
    }
}

/**
 * uacAddControlRows10() - Add an entity's control rows to the model
 * (behaviour §10).
 * @build: the pass.
 * @parsed: the entity, as read.
 *
 * - A feature unit: a row per set bit (uacAddFeatureRows10()).
 * - A selector unit: it has no bitmap. One with more than one pin gets its
 *   selector row; with one pin there is nothing to choose.
 * - A mixer unit: its crosspoint rows are added by the shared sweep.
 * - Terminals, processing and extension units: none.
 */
void uacAddControlRows10(struct UacBuild *build, const struct UacParsed *parsed)
{
    struct UacControl selector =
    {
        .uct_Channel = UAC_MASTER_CHANNEL,
        .uct_Entity = parsed->upd_Entity.ue_ID,
        .uct_Kind = UACC_SELECTOR,
        .uct_Access = UACA_READ | UACA_WRITE,
    };

    if((parsed->upd_Entity.ue_Kind == UACE_SELECTOR) && (parsed->upd_Entity.ue_SourceCount > 1))
    {
        uacBuildControl(build, &selector);
    }
    uacAddFeatureRows10(build, parsed);
}
