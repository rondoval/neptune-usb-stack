#ifndef UAC_WIRE20_H
#define UAC_WIRE20_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the 2.0 wire layouts
 *----------------------------------------------------------------------------
 * Every Audio Device Class 2.0 descriptor, reply and message the class
 * reads, on top of what every version shares (uac_wire.h), whose rules they
 * follow: packed, byte fields, multi-byte fields read with uacLe16() and
 * uacLe32(). Names are prefixed with the document: ADC2_ and Adc2 for the
 * Audio Device Class 2.0, FMT2_ and Fmt2 for its Audio Data Formats.
 */

#include "model/uac_wire.h"

/* ADC 2.0 A.6: the interface protocol that names 2.0 */
#define ADC2_PROTOCOL_VERSION_20   0x20

/* ADC 2.0 A.8: class-specific descriptor types */
#define ADC2_CS_INTERFACE          0x24
#define ADC2_CS_ENDPOINT           0x25

/* ADC 2.0 A.9: AudioControl descriptor subtypes */
#define ADC2_AC_HEADER             0x01
#define ADC2_AC_INPUT_TERMINAL     0x02
#define ADC2_AC_OUTPUT_TERMINAL    0x03
#define ADC2_AC_MIXER_UNIT         0x04
#define ADC2_AC_SELECTOR_UNIT      0x05
#define ADC2_AC_FEATURE_UNIT       0x06
#define ADC2_AC_EFFECT_UNIT        0x07
#define ADC2_AC_PROCESSING_UNIT    0x08
#define ADC2_AC_EXTENSION_UNIT     0x09
#define ADC2_AC_CLOCK_SOURCE       0x0a
#define ADC2_AC_CLOCK_SELECTOR     0x0b
#define ADC2_AC_CLOCK_MULTIPLIER   0x0c
#define ADC2_AC_RATE_CONVERTER     0x0d

/* ADC 2.0 A.10, A.13: AudioStreaming and endpoint descriptor subtypes */
#define ADC2_AS_GENERAL            0x01
#define ADC2_AS_FORMAT_TYPE        0x02
#define ADC2_EP_GENERAL            0x01

/* ADC 2.0 A.14: request codes */
#define ADC2_CUR                   0x01
#define ADC2_RANGE                 0x02

/* ADC 2.0 A.17: control selectors */
#define ADC2_CS_SAM_FREQ_CONTROL        0x01
#define ADC2_CS_CLOCK_VALID_CONTROL     0x02
#define ADC2_CX_CLOCK_SELECTOR_CONTROL  0x01
#define ADC2_TE_COPY_PROTECT_CONTROL    0x01
#define ADC2_TE_CONNECTOR_CONTROL       0x02
#define ADC2_TE_OVERLOAD_CONTROL        0x03
#define ADC2_TE_UNDERFLOW_CONTROL       0x05
#define ADC2_TE_OVERFLOW_CONTROL        0x06
#define ADC2_TE_PHANTOM_POWER_CONTROL   0x08
#define ADC2_MU_MIXER_CONTROL           0x01
#define ADC2_MU_UNDERFLOW_CONTROL       0x03
#define ADC2_MU_OVERFLOW_CONTROL        0x04
#define ADC2_SU_SELECTOR_CONTROL        0x01
#define ADC2_FU_MUTE_CONTROL            0x01
#define ADC2_FU_VOLUME_CONTROL          0x02
#define ADC2_FU_BASS_CONTROL            0x03
#define ADC2_FU_MID_CONTROL             0x04
#define ADC2_FU_TREBLE_CONTROL          0x05
#define ADC2_FU_GRAPHIC_EQ_CONTROL      0x06
#define ADC2_FU_AGC_CONTROL             0x07
#define ADC2_FU_DELAY_CONTROL           0x08
#define ADC2_FU_BASS_BOOST_CONTROL      0x09
#define ADC2_FU_LOUDNESS_CONTROL        0x0a
#define ADC2_FU_INPUT_GAIN_CONTROL      0x0b
#define ADC2_FU_INPUT_GAIN_PAD_CONTROL  0x0c
#define ADC2_FU_PHASE_INVERTER_CONTROL  0x0d
#define ADC2_FU_UNDERFLOW_CONTROL       0x0e
#define ADC2_FU_OVERFLOW_CONTROL        0x0f
#define ADC2_FU_HIGHPASS_FILTER_CONTROL 0x11
#define ADC2_AS_ACT_ALT_SETTING_CONTROL 0x01
#define ADC2_AS_VAL_ALT_SETTINGS_CONTROL 0x02
#define ADC2_EP_PITCH_CONTROL           0x01

/* ADC 2.0 §4.7.2: a control's bit pair in a bmControls field */
#define ADC2_CONTROL_BITS          2
#define ADC2_CONTROL_MASK          0x03
#define ADC2_CONTROL_READ_ONLY     0x01
#define ADC2_CONTROL_WRITABLE      0x03

/* ADC 2.0 §4.10.1.2: class-specific endpoint bmAttributes and lock delay
   units (0: undefined) */
#define ADC2_EP_MAX_PACKETS_ONLY   0x80
#define ADC2_LOCK_DELAY_MS         1
#define ADC2_LOCK_DELAY_SAMPLES    2

/* ADC 2.0 §6.1: status message bInfo */
#define ADC2_STATUS_VENDOR         0x01
#define ADC2_STATUS_ENDPOINT       0x02

/* ADC 2.0 §5.2.2: wValue's low byte holds a channel number (CN) or a mixer
   control number (MCN); a mixer has n inputs times m outputs of them, at
   most 256 (§4.7.2.6), and crosspoint [u, v] is MCN (u - 1) * m + (v - 1) */
#define ADC2_CONTROL_NUMBERS       256
#define ADC2_MIXER_CONTROLS        256

/* ADC 2.0 §4.1: a channel config's spatial positions are its bits 0 to 26;
   bit 31 is raw data */
#define ADC2_CHANNEL_POSITIONS     27
#define ADC2_CHANNEL_RAW_DATA      0x80000000

/* FMT 2.0 A.1, A.2.1: format types and Type I bmFormats bits */
#define FMT2_FORMAT_TYPE_I         0x01
#define FMT2_PCM                   0x00000001
#define FMT2_TYPE_I_RAW_DATA       0x80000000

#pragma pack(1)

/* The head every clock entity, terminal and unit descriptor shares: its ID
   is the fourth byte (ADC 2.0 §4.7.2) */
struct Adc2EntityDesc
{
    UBYTE bLength;            /* bytes of this descriptor */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_*: which clock entity, terminal or unit */
    UBYTE bEntityID;          /* its ID, unique in the function, used in requests; 0 is reserved */
};

/* ADC 2.0 Table 4-1: an audio channel cluster, as terminals, units and the
   AS general descriptor embed it */
struct Adc2Cluster
{
    UBYTE bNrChannels;        /* logical channels in the cluster */
    UBYTE bmChannelConfig[4]; /* one bit per spatial position present, bit 31 raw data; little-endian */
    UBYTE iChannelNames;      /* string index naming the first channel without a predefined position, 0: none */
};

/* ADC 2.0 Table 4-5 */
struct Adc2AcHeaderDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 9 */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_HEADER */
    UBYTE bcdADC[2];          /* class release in binary-coded decimal, 0x0200; little-endian */
    UBYTE bCategory;          /* the function's primary use, a category code (ADC 2.0 A.7) */
    UBYTE wTotalLength[2];    /* bytes of this header and every entity descriptor after it, little-endian */
    UBYTE bmControls;         /* bits 1:0 latency control */
};

/* ADC 2.0 Table 4-6 */
struct Adc2ClockSourceDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 8 */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_CLOCK_SOURCE */
    UBYTE bClockID;           /* its ID, unique in the function, used in requests */
    UBYTE bmAttributes;       /* bits 1:0 clock type: external, fixed, variable, programmable; bit 2 SOF-locked */
    UBYTE bmControls;         /* bit pairs: frequency control, validity control */
    UBYTE bAssocTerminal;     /* ID of the terminal associated with it, 0: none */
    UBYTE iClockSource;       /* string index of its name, 0: none */
};

/* ADC 2.0 Tables 4-7 and 4-12: a selector's head; baSourceID[p] and the
   tail follow */
struct Adc2SelectorDesc
{
    UBYTE bLength;            /* bytes of the whole descriptor */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_CLOCK_SELECTOR, ADC2_AC_SELECTOR_UNIT or ADC2_AC_MIXER_UNIT */
    UBYTE bEntityID;          /* its ID, unique in the function, used in requests */
    UBYTE bNrInPins;          /* input pins p, one source ID each after this head */
};

struct Adc2SelectorTail
{
    UBYTE bmControls; /* bits 1:0 the selector (or clock selector) control */
    UBYTE iSelector;  /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-8 */
struct Adc2ClockMultiplierDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 7 */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_CLOCK_MULTIPLIER */
    UBYTE bClockID;           /* its ID, unique in the function, used in requests */
    UBYTE bCSourceID;         /* ID of the clock entity on its clock input pin */
    UBYTE bmControls;         /* bit pairs: numerator control, denominator control; read-only */
    UBYTE iClockMultiplier;   /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-9 */
struct Adc2InputTerminalDesc
{
    UBYTE bLength;              /* bytes of this descriptor: 17 */
    UBYTE bDescriptorType;      /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype;   /* ADC2_AC_INPUT_TERMINAL */
    UBYTE bTerminalID;          /* its ID, unique in the function, used in requests */
    UBYTE wTerminalType[2];     /* terminal type code (Terminal Types 2.0), little-endian */
    UBYTE bAssocTerminal;       /* ID of the output terminal paired with it, 0: none */
    UBYTE bCSourceID;           /* ID of the clock entity on its clock input pin */
    struct Adc2Cluster Cluster; /* the channels on its output pin */
    UBYTE bmControls[2];        /* bit pairs from copy protect (bits 1:0) to phantom power (13:12), little-endian */
    UBYTE iTerminal;            /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-10 */
struct Adc2OutputTerminalDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 12 */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_OUTPUT_TERMINAL */
    UBYTE bTerminalID;        /* its ID, unique in the function, used in requests */
    UBYTE wTerminalType[2];   /* terminal type code (Terminal Types 2.0), little-endian */
    UBYTE bAssocTerminal;     /* ID of the input terminal paired with it, 0: none */
    UBYTE bSourceID;          /* ID of the unit or terminal on its input pin */
    UBYTE bCSourceID;         /* ID of the clock entity on its clock input pin */
    UBYTE bmControls[2];      /* bit pairs: copy protect, connector, overload, underflow, overflow; little-endian */
    UBYTE iTerminal;          /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-11: the mixer's head is a selector's; baSourceID[p], a
   cluster, bmMixerControls[N], then this */
struct Adc2MixerTail
{
    UBYTE bmControls; /* bit pairs: cluster, underflow, overflow */
    UBYTE iMixer;     /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-13: the head; bmaControls[ch + 1][4] and iFeature follow */
struct Adc2FeatureUnitDesc
{
    UBYTE bLength;            /* bytes of the whole descriptor: 6 + 4 * (channels + 1) */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_FEATURE_UNIT */
    UBYTE bUnitID;            /* its ID, unique in the function, used in requests */
    UBYTE bSourceID;          /* ID of the unit or terminal on its input pin */
};

/* ADC 2.0 Table 4-14 */
struct Adc2RateConverterDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 8 */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_RATE_CONVERTER */
    UBYTE bUnitID;            /* its ID, unique in the function, used in requests */
    UBYTE bSourceID;          /* ID of the unit or terminal on its input pin */
    UBYTE bCSourceInID;       /* ID of the clock entity of its input side */
    UBYTE bCSourceOutID;      /* ID of the clock entity of its output side */
    UBYTE iSRC;               /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-15: the head; bmaControls[ch + 1][4] and iEffects follow */
struct Adc2EffectUnitDesc
{
    UBYTE bLength;            /* bytes of the whole descriptor */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_EFFECT_UNIT */
    UBYTE bUnitID;            /* its ID, unique in the function, used in requests */
    UBYTE wEffectType[2];     /* effect type code (ADC 2.0 A.11), little-endian */
    UBYTE bSourceID;          /* ID of the unit or terminal on its input pin */
};

/* ADC 2.0 Tables 4-20 and 4-24: processing and extension units start so;
   baSourceID[p], then a cluster, then their tails */
struct Adc2ProcessingUnitDesc
{
    UBYTE bLength;            /* bytes of the whole descriptor */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AC_PROCESSING_UNIT or ADC2_AC_EXTENSION_UNIT */
    UBYTE bUnitID;            /* its ID, unique in the function, used in requests */
    UBYTE wProcessType[2];    /* process type (ADC 2.0 A.12), or an extension unit's vendor code; little-endian */
    UBYTE bNrInPins;          /* input pins p, one source ID each after this head */
};

struct Adc2ProcessingTail
{
    UBYTE bmControls[2]; /* bits 1:0 enable control, the rest process-specific; little-endian */
    UBYTE iProcessing;   /* string index of its name, 0: none */
};

struct Adc2ExtensionTail
{
    UBYTE bmControls; /* bit pairs: enable, cluster, underflow, overflow */
    UBYTE iExtension; /* string index of its name, 0: none */
};

/* ADC 2.0 Table 4-27 */
struct Adc2AsGeneralDesc
{
    UBYTE bLength;              /* bytes of this descriptor: 16 */
    UBYTE bDescriptorType;      /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype;   /* ADC2_AS_GENERAL */
    UBYTE bTerminalLink;        /* ID of the terminal this interface connects to */
    UBYTE bmControls;           /* bit pairs: active alternate setting, valid alternate settings; read-only */
    UBYTE bFormatType;          /* the format type in use (FMT 2.0 A.1) */
    UBYTE bmFormats[4];         /* the audio data formats it can carry, FMT2_* bits; little-endian */
    struct Adc2Cluster Cluster; /* the physical channels in the stream */
};

/* FMT 2.0 Table 2-2 */
struct Fmt2TypeIFormatDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 6 */
    UBYTE bDescriptorType;    /* ADC2_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC2_AS_FORMAT_TYPE */
    UBYTE bFormatType;        /* FMT2_FORMAT_TYPE_I */
    UBYTE bSubslotSize;       /* bytes of one audio subslot: 1, 2, 3 or 4 */
    UBYTE bBitResolution;     /* bits of the subslot actually used, at most 8 * bSubslotSize */
};

/* ADC 2.0 Table 4-34 */
struct Adc2CsEndpointDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 8 */
    UBYTE bDescriptorType;    /* ADC2_CS_ENDPOINT */
    UBYTE bDescriptorSubtype; /* ADC2_EP_GENERAL */
    UBYTE bmAttributes;       /* bit 7 (ADC2_EP_MAX_PACKETS_ONLY): packets must be wMaxPacketSize long */
    UBYTE bmControls;         /* bit pairs: pitch, data overrun, data underrun */
    UBYTE bLockDelayUnits;    /* unit of wLockDelay: 0 undefined, 1 milliseconds, 2 decoded PCM samples */
    UBYTE wLockDelay[2];      /* time the clock recovery takes to lock, little-endian; 0 for asynchronous */
};

/* ADC 2.0 §5.2.3: a RANGE reply is a count, then subranges of MIN, MAX and
   RES, each 1, 2 or 4 bytes wide by the control's layout */
struct Adc2RangeHeader
{
    UBYTE wNumSubRanges[2]; /* subranges that follow, little-endian */
};

/* ADC 2.0 §6.1, Table 6-1 */
struct Adc2StatusMessage
{
    UBYTE bInfo;      /* bit 0 vendor-specific, bit 1 from an endpoint rather than an interface */
    UBYTE bAttribute; /* what changed: ADC2_CUR, ADC2_RANGE, or 3 for a memory (MEM) */
    UBYTE wValue[2];  /* control selector in the high byte, channel or mixer control number in the low; little-endian */
    UBYTE wIndex[2];  /* entity ID or 0 in the high byte, interface or endpoint in the low; little-endian */
};

#pragma pack()

_Static_assert(sizeof(struct Adc2EntityDesc) == 4, "entity head");
_Static_assert(sizeof(struct Adc2Cluster) == 6, "channel cluster");
_Static_assert(sizeof(struct Adc2AcHeaderDesc) == 9, "AC header");
_Static_assert(sizeof(struct Adc2ClockSourceDesc) == 8, "clock source");
_Static_assert(sizeof(struct Adc2SelectorDesc) == 5, "selector head");
_Static_assert(sizeof(struct Adc2SelectorTail) == 2, "selector tail");
_Static_assert(sizeof(struct Adc2ClockMultiplierDesc) == 7, "clock multiplier");
_Static_assert(sizeof(struct Adc2InputTerminalDesc) == 17, "input terminal");
_Static_assert(sizeof(struct Adc2OutputTerminalDesc) == 12, "output terminal");
_Static_assert(sizeof(struct Adc2MixerTail) == 2, "mixer tail");
_Static_assert(sizeof(struct Adc2FeatureUnitDesc) == 5, "feature unit head");
_Static_assert(sizeof(struct Adc2RateConverterDesc) == 8, "sampling rate converter");
_Static_assert(sizeof(struct Adc2EffectUnitDesc) == 7, "effect unit head");
_Static_assert(sizeof(struct Adc2ProcessingUnitDesc) == 7, "processing unit head");
_Static_assert(sizeof(struct Adc2ProcessingTail) == 3, "processing unit tail");
_Static_assert(sizeof(struct Adc2ExtensionTail) == 2, "extension unit tail");
_Static_assert(sizeof(struct Adc2AsGeneralDesc) == 16, "AS general");
_Static_assert(sizeof(struct Fmt2TypeIFormatDesc) == 6, "Type I format");
_Static_assert(sizeof(struct Adc2CsEndpointDesc) == 8, "class-specific endpoint");
_Static_assert(sizeof(struct Adc2RangeHeader) == 2, "RANGE header");
_Static_assert(sizeof(struct Adc2StatusMessage) == 6, "status message");

/**
 * uacControlAccess() - Read one control's bit pair from a bmControls field.
 * @controls: the field, already assembled from its bytes.
 * @index: the control's pair index, from 0.
 *
 * Return: 0 (absent), ADC2_CONTROL_READ_ONLY or ADC2_CONTROL_WRITABLE. The
 * forbidden pair 10 counts as absent (ADC 2.0 §4.7.2).
 */
static inline UBYTE uacControlAccess(ULONG controls, ULONG index)
{
    UBYTE pair = (UBYTE) ((controls >> (index * ADC2_CONTROL_BITS)) & ADC2_CONTROL_MASK);

    return (pair & ADC2_CONTROL_READ_ONLY) ? pair : 0;
}

#endif /* UAC_WIRE20_H */
