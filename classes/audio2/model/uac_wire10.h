#ifndef UAC_WIRE10_H
#define UAC_WIRE10_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the 1.0 wire layouts
 *----------------------------------------------------------------------------
 * Every Audio Device Class 1.0 descriptor, request and status word the class
 * reads, on top of what every version shares (uac_wire.h), whose rules they
 * follow: packed, byte fields, multi-byte fields read with uacLe16() and
 * uacLe24(). Names are prefixed with the document: ADC1_ and Adc1 for the
 * Audio Device Class 1.0, FMT1_ and Fmt1 for its Audio Data Formats.
 *
 * Several 1.0 descriptors have variable parts in their middle, so a struct
 * can only give the part up to the first of them; the parser's comments give
 * the whole layout where it reads one.
 */

#include "model/uac_wire.h"

/* ADC 1.0 A.5: AudioControl descriptor subtypes */
#define ADC1_AC_INPUT_TERMINAL     0x02
#define ADC1_AC_OUTPUT_TERMINAL    0x03
#define ADC1_AC_MIXER_UNIT         0x04
#define ADC1_AC_SELECTOR_UNIT      0x05
#define ADC1_AC_FEATURE_UNIT       0x06
#define ADC1_AC_PROCESSING_UNIT    0x07
#define ADC1_AC_EXTENSION_UNIT     0x08

/* ADC 1.0 A.9: request codes. A GET is its SET with bit 7 set */
#define ADC1_SET_CUR               0x01
#define ADC1_SET_RES               0x04
#define ADC1_GET_CUR               0x81
#define ADC1_GET_MIN               0x82
#define ADC1_GET_MAX               0x83
#define ADC1_GET_RES               0x84
#define ADC1_GET_STAT              0xff
#define ADC1_REQUEST_GET           0x80   /* the bit that makes a request code a GET */

/* ADC 1.0 A.10.2, A.10.5: control selectors. A feature unit's are also the
   control's bit number + 1 in bmaControls (Table 4-7) */
#define ADC1_FU_MUTE_CONTROL       0x01
#define ADC1_FU_VOLUME_CONTROL     0x02
#define ADC1_FU_BASS_CONTROL       0x03
#define ADC1_FU_MID_CONTROL        0x04
#define ADC1_FU_TREBLE_CONTROL     0x05
#define ADC1_FU_GRAPHIC_EQ_CONTROL 0x06
#define ADC1_FU_AGC_CONTROL        0x07
#define ADC1_FU_DELAY_CONTROL      0x08
#define ADC1_FU_BASS_BOOST_CONTROL 0x09
#define ADC1_FU_LOUDNESS_CONTROL   0x0a
#define ADC1_EP_SAMPLING_FREQ_CONTROL 0x01
#define ADC1_EP_PITCH_CONTROL      0x02

/* ADC 1.0 Table 4-7: the controls a feature unit's bitmap has a bit for */
#define ADC1_FEATURE_CONTROLS      10

/* ADC 1.0 §3.7.2.3: a channel config's spatial positions are its bits 0 to
   11, the same positions as the first twelve of ADC 2.0 §4.1 */
#define ADC1_CHANNEL_POSITIONS     12

/* ADC 1.0 Table 4-21: class-specific endpoint bmAttributes */
#define ADC1_EP_SAMPLING_FREQ      0x01
#define ADC1_EP_PITCH              0x02
#define ADC1_EP_MAX_PACKETS_ONLY   0x80

/* ADC 1.0 Table 4-22: bRefresh of a synch endpoint, which has a new value
   every 2^bRefresh frames */
#define ADC1_REFRESH_MIN           1
#define ADC1_REFRESH_MAX           9

/* ADC 1.0 Table 3-1: a status word's bStatusType */
#define ADC1_STATUS_ORIGINATOR_MASK 0x0f
#define ADC1_STATUS_FROM_CONTROL   0x00   /* the AudioControl interface: bOriginator is an entity ID */
#define ADC1_STATUS_FROM_STREAMING 0x01   /* an AudioStreaming interface: its number */
#define ADC1_STATUS_FROM_ENDPOINT  0x02   /* an AudioStreaming endpoint: its address */
#define ADC1_STATUS_MEMORY_CHANGED 0x40

/* FMT 1.0 A.1.1, A.2: Type I format tags and the format type code. Tags of
   0x0000 and from FMT1_VENDOR_TAGS on count as PCM */
#define FMT1_PCM                   0x0001
#define FMT1_PCM8                  0x0002
#define FMT1_IEEE_FLOAT            0x0003
#define FMT1_ALAW                  0x0004
#define FMT1_MULAW                 0x0005
#define FMT1_VENDOR_TAGS           0x0040
#define FMT1_FORMAT_TYPE_I         0x01
#define FMT1_RATE_BYTES            3      /* a sampling frequency field, in Hz */

#pragma pack(1)

/* The head every terminal and unit descriptor shares: its ID is the fourth
   byte (ADC 1.0 §4.3.2) */
struct Adc1EntityDesc
{
    UBYTE bLength;            /* bytes of this descriptor */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC1_AC_*: which terminal or unit */
    UBYTE bEntityID;          /* its ID, unique in the function, used in requests; 0 is reserved */
};

/* ADC 1.0 §3.7.2.3: an audio channel cluster, as terminals and units embed
   it */
struct Adc1Cluster
{
    UBYTE bNrChannels;       /* logical channels in the cluster */
    UBYTE wChannelConfig[2]; /* one bit per spatial position present; little-endian */
    UBYTE iChannelNames;     /* string index naming the first channel without a predefined position, 0: none */
};

/* ADC 1.0 Table 4-2: the fixed part; baInterfaceNr, a byte per interface,
   follows */
struct Adc1AcHeaderDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 8 + bInCollection */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC_AC_HEADER */
    UBYTE bcdADC[2];          /* class release in binary-coded decimal, 0x0100; little-endian */
    UBYTE wTotalLength[2];    /* bytes of the header and every unit and terminal descriptor; little-endian */
    UBYTE bInCollection;      /* AudioStreaming and MIDIStreaming interfaces in the collection */
};

/* ADC 1.0 Table 4-3 */
struct Adc1InputTerminalDesc
{
    UBYTE bLength;              /* bytes of this descriptor: 12 */
    UBYTE bDescriptorType;      /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype;   /* ADC1_AC_INPUT_TERMINAL */
    UBYTE bTerminalID;          /* its ID */
    UBYTE wTerminalType[2];     /* TERMT_*; little-endian */
    UBYTE bAssocTerminal;       /* the output terminal it belongs with, 0: none */
    struct Adc1Cluster Cluster; /* the channels on its output pin */
    UBYTE iTerminal;            /* string index of its name, 0: none */
};

/* ADC 1.0 Table 4-4 */
struct Adc1OutputTerminalDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 9 */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC1_AC_OUTPUT_TERMINAL */
    UBYTE bTerminalID;        /* its ID */
    UBYTE wTerminalType[2];   /* TERMT_*; little-endian */
    UBYTE bAssocTerminal;     /* the input terminal it belongs with, 0: none */
    UBYTE bSourceID;          /* the unit or terminal it is fed from */
    UBYTE iTerminal;          /* string index of its name, 0: none */
};

/* ADC 1.0 Tables 4-5 and 4-6: the head of a mixer or selector unit; the pins'
   source IDs follow */
struct Adc1PinsDesc
{
    UBYTE bLength;            /* bytes of this descriptor */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC1_AC_MIXER_UNIT or ADC1_AC_SELECTOR_UNIT */
    UBYTE bUnitID;            /* its ID */
    UBYTE bNrInPins;          /* input pins: p */
};

/* ADC 1.0 Table 4-7: the head of a feature unit; the bitmaps follow, then
   iFeature */
struct Adc1FeatureUnitDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 7 + (ch + 1) * bControlSize */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC1_AC_FEATURE_UNIT */
    UBYTE bUnitID;            /* its ID */
    UBYTE bSourceID;          /* the unit or terminal it is fed from */
    UBYTE bControlSize;       /* bytes of each bitmap: n */
};

/* ADC 1.0 Tables 4-8 and 4-15: the head of a processing or extension unit;
   the pins' source IDs follow */
struct Adc1ProcessingUnitDesc
{
    UBYTE bLength;            /* bytes of this descriptor */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC1_AC_PROCESSING_UNIT or ADC1_AC_EXTENSION_UNIT */
    UBYTE bUnitID;            /* its ID */
    UBYTE wProcessType[2];    /* what it does, or the vendor's extension code; little-endian */
    UBYTE bNrInPins;          /* input pins: p */
};

/* ADC 1.0 Table 4-19 */
struct Adc1AsGeneralDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 7 */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC_AS_GENERAL */
    UBYTE bTerminalLink;      /* the terminal the interface's endpoint is connected to */
    UBYTE bDelay;             /* the data path's delay, in frames */
    UBYTE wFormatTag[2];      /* FMT1_*: the data format; little-endian */
};

/* FMT 1.0 Table 2-1: the fixed part; the sampling frequencies follow, each
   FMT1_RATE_BYTES long: the lower and upper end of a range for bSamFreqType
   0 (Table 2-2), else bSamFreqType rates (Table 2-3) */
struct Fmt1TypeIFormatDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 8 + 3 * ns, or 14 for a range */
    UBYTE bDescriptorType;    /* ADC_CS_INTERFACE */
    UBYTE bDescriptorSubtype; /* ADC_AS_FORMAT_TYPE */
    UBYTE bFormatType;        /* FMT1_FORMAT_TYPE_I */
    UBYTE bNrChannels;        /* physical channels in the stream */
    UBYTE bSubframeSize;      /* bytes one sample takes: 1 to 4 */
    UBYTE bBitResolution;     /* bits used of them */
    UBYTE bSamFreqType;       /* 0: a continuous range; else the number of rates listed: ns */
};

/* ADC 1.0 Tables 4-20 and 4-22: an audio endpoint's descriptor is two bytes
   longer than USB's */
struct Adc1EndpointDesc
{
    struct Usb2EndpointDesc Endpoint; /* the standard fields */
    UBYTE bRefresh;                   /* a synch endpoint gives a new value every 2^this frames, 1 to 9
                                         (ADC1_REFRESH_MIN to ADC1_REFRESH_MAX); else 0 */
    UBYTE bSynchAddress;              /* a data endpoint: the address of its synch endpoint, 0: none; else 0 */
};

/* ADC 1.0 Table 4-21 */
struct Adc1CsEndpointDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 7 */
    UBYTE bDescriptorType;    /* ADC_CS_ENDPOINT */
    UBYTE bDescriptorSubtype; /* ADC_EP_GENERAL */
    UBYTE bmAttributes;       /* ADC1_EP_*: the controls it has, and MaxPacketsOnly */
    UBYTE bLockDelayUnits;    /* ADC_LOCK_DELAY_*, 0: undefined */
    UBYTE wLockDelay[2];      /* the time its clock recovery needs to lock; little-endian */
};

/* ADC 1.0 Table 3-1 */
struct Adc1StatusWord
{
    UBYTE bStatusType;        /* ADC1_STATUS_*: bits 3..0 who it is from, bit 6 memory changed, bit 7 interrupt
                                 pending */
    UBYTE bOriginator;        /* the entity ID, interface number or endpoint address */
};

#pragma pack()

_Static_assert(sizeof(struct Adc1EntityDesc) == 4, "entity head");
_Static_assert(sizeof(struct Adc1Cluster) == 4, "channel cluster");
_Static_assert(sizeof(struct Adc1AcHeaderDesc) == 8, "AC header");
_Static_assert(sizeof(struct Adc1InputTerminalDesc) == 12, "input terminal");
_Static_assert(sizeof(struct Adc1OutputTerminalDesc) == 9, "output terminal");
_Static_assert(sizeof(struct Adc1PinsDesc) == 5, "mixer and selector head");
_Static_assert(sizeof(struct Adc1FeatureUnitDesc) == 6, "feature unit head");
_Static_assert(sizeof(struct Adc1ProcessingUnitDesc) == 7, "processing unit head");
_Static_assert(sizeof(struct Adc1AsGeneralDesc) == 7, "AS general");
_Static_assert(sizeof(struct Fmt1TypeIFormatDesc) == 8, "Type I format");
_Static_assert(sizeof(struct Adc1EndpointDesc) == 9, "audio endpoint");
_Static_assert(sizeof(struct Adc1CsEndpointDesc) == 7, "class-specific endpoint");
_Static_assert(sizeof(struct Adc1StatusWord) == 2, "status word");

#endif /* UAC_WIRE10_H */
