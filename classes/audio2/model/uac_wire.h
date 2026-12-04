#ifndef UAC_WIRE_H
#define UAC_WIRE_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: wire layouts every version shares
 *----------------------------------------------------------------------------
 * The USB descriptors an audio function of any version uses, the audio codes
 * every version gives the same value, and the byte helpers. A version's own
 * descriptors, requests and messages are in its header (uac_wire20.h).
 *
 * Descriptors are packed structures with byte fields. Multi-byte fields are
 * byte arrays read with uacLe16(), uacLe24(), uacLe32() and uacLe(): descriptors sit
 * at any address and USB is little-endian, so the same code runs on the host
 * and on the 68k.
 *
 * Names are the specification's, prefixed with the document: USB2_ and Usb2
 * for USB 2.0 (what devices/usb.h has no names for), Usb3 for the USB 3.2
 * endpoint companions, ADC_ for codes every Audio Device Class version
 * shares, TERMT_ for the terminal types (the same in Termt 1.0 and 2.0). The
 * USB framework's own codes (UDT_*, URTF_*, USR_*, USEAF_*) come from
 * devices/usb.h.
 */

#include <exec/types.h>
#include <devices/usb.h>

#include "common/cls_bits.h"

/* USB 2.0 §9.6.6: endpoint fields devices/usb.h has no names for; its
   USEAF_* values are the fields once shifted and masked */
#define USB2_EP_DIR_IN             0x80
#define USB2_EP_XFER_MASK          0x03
#define USB2_EP_SYNC_SHIFT         2
#define USB2_EP_SYNC_MASK          0x03
#define USB2_EP_USAGE_SHIFT        4
#define USB2_EP_USAGE_MASK         0x03

/* USB 2.0 §9.6.6: wMaxPacketSize, bits 10:0 the size, bits 12:11 the
   additional transactions per microframe */
#define USB2_MAXPACKET_SIZE_MASK   0x07ff
#define USB2_MAXPACKET_MULT_SHIFT  11
#define USB2_MAXPACKET_MULT_MASK   0x03

/* ADC 1.0 A.2, ADC 2.0 A.5: interface subclasses (the class is devices/usb.h's
   AUDIO_CLASSCODE) */
#define ADC_SUBCLASS_AUDIOCONTROL  0x01
#define ADC_SUBCLASS_STREAMING     0x02

/* bInterfaceProtocol of an Audio interface names the version of the
   specification its function follows (ADC 1.0 A.3, which defines none; ADC
   2.0 A.6; ADC 3.0 A.6) */
#define ADC_PROTOCOL_10            0x00
#define ADC_PROTOCOL_20            0x20
#define ADC_PROTOCOL_30            0x30

/* Class-specific descriptor types and the subtypes every version numbers
   alike (ADC 1.0 §A.4 to §A.8, ADC 2.0 §A.8 to §A.13) */
#define ADC_CS_INTERFACE           0x24
#define ADC_CS_ENDPOINT            0x25
#define ADC_AC_HEADER              0x01   /* AudioControl: the header */
#define ADC_AS_GENERAL             0x01   /* AudioStreaming: the AS general descriptor */
#define ADC_AS_FORMAT_TYPE         0x02   /* AudioStreaming: the format type descriptor */
#define ADC_EP_GENERAL             0x01   /* class-specific endpoint: the general descriptor */

/* The units of a class-specific endpoint's lock delay, 0: undefined (ADC 1.0
   Table 4-21, ADC 2.0 §4.10.1.2) */
#define ADC_LOCK_DELAY_MS          1
#define ADC_LOCK_DELAY_SAMPLES     2

/* Termt 1.0 and 2.0 (Termt 2.0 §2): terminal types the class tells apart.
   The high byte is the type's class, and a class's "undefined" type
   (TERMT_*_CLASS) stands for the whole class */
#define TERMT_TYPE_CLASS_MASK            0xff00
#define TERMT_USB_CLASS                  0x0100   /* §2.1: a USB streaming terminal */
#define TERMT_INPUT_CLASS                0x0200   /* §2.2 */
#define TERMT_MICROPHONE                 0x0201
#define TERMT_DESKTOP_MICROPHONE         0x0202
#define TERMT_PERSONAL_MICROPHONE        0x0203   /* head-mounted or clip-on */
#define TERMT_MICROPHONE_ARRAY           0x0205
#define TERMT_OUTPUT_CLASS               0x0300   /* §2.3 */
#define TERMT_OUTPUT_SPEAKER             0x0301
#define TERMT_HEADPHONES                 0x0302
#define TERMT_DESKTOP_SPEAKER            0x0304
#define TERMT_ROOM_SPEAKER               0x0305
#define TERMT_LOW_FREQUENCY_SPEAKER      0x0307   /* a subwoofer */
#define TERMT_BIDIRECTIONAL_CLASS        0x0400   /* §2.4 */
#define TERMT_HEADSET                    0x0402
#define TERMT_TELEPHONY_CLASS            0x0500   /* §2.5 */
#define TERMT_EXTERNAL_CLASS             0x0600   /* §2.6 */
#define TERMT_ANALOG_CONNECTOR           0x0601
#define TERMT_DIGITAL_INTERFACE          0x0602
#define TERMT_LINE_CONNECTOR             0x0603
#define TERMT_SPDIF_INTERFACE            0x0605
#define TERMT_ADAT_LIGHTPIPE             0x0608
#define TERMT_EMBEDDED_CLASS             0x0700   /* §2.7 */

#pragma pack(1)

/* ADC 2.0 Table 4-3 */
struct Usb2IadDesc
{
    UBYTE bLength;           /* bytes of this descriptor: 8 */
    UBYTE bDescriptorType;   /* UDT_INTERFACE_ASSOCIATION */
    UBYTE bFirstInterface;   /* number of the function's first interface */
    UBYTE bInterfaceCount;   /* contiguous interfaces the function spans */
    UBYTE bFunctionClass;    /* class code, AUDIO_CLASSCODE for an audio function */
    UBYTE bFunctionSubClass; /* subclass code, 0 (undefined) for audio */
    UBYTE bFunctionProtocol; /* protocol code, 0x20 for ADC 2.0 */
    UBYTE iFunction;         /* string index of its name, 0: none */
};

/* USB 2.0 §9.6.5; ADC 2.0 Tables 4-4 and 4-26 */
struct Usb2InterfaceDesc
{
    UBYTE bLength;            /* bytes of this descriptor: 9 */
    UBYTE bDescriptorType;    /* UDT_INTERFACE */
    UBYTE bInterfaceNumber;   /* zero-based number within the configuration */
    UBYTE bAlternateSetting;  /* alternate setting number, 0 for AudioControl */
    UBYTE bNumEndpoints;      /* endpoints besides endpoint 0 */
    UBYTE bInterfaceClass;    /* class code, AUDIO_CLASSCODE for audio */
    UBYTE bInterfaceSubClass; /* subclass, ADC_SUBCLASS_AUDIOCONTROL or ADC_SUBCLASS_STREAMING for audio */
    UBYTE bInterfaceProtocol; /* protocol, for audio the version's: 0x20 for ADC 2.0 */
    UBYTE iInterface;         /* string index of its name, 0: none */
};

/* USB 2.0 §9.6.6; ADC 2.0 Tables 4-25, 4-33 and 4-35 */
struct Usb2EndpointDesc
{
    UBYTE bLength;           /* bytes of this descriptor: 7 */
    UBYTE bDescriptorType;   /* UDT_ENDPOINT */
    UBYTE bEndpointAddress;  /* bit 7 direction (1: IN), bits 3:0 the endpoint number */
    UBYTE bmAttributes;      /* bits 1:0 transfer type, 3:2 synchronisation type, 5:4 usage type */
    UBYTE wMaxPacketSize[2]; /* bits 10:0 bytes per packet, 12:11 extra transactions per microframe; little-endian */
    UBYTE bInterval;         /* polling period, 2^(n - 1) frames or microframes; n frames for full-speed interrupt */
};

/* USB 3.2 §9.6.7 and §9.6.8: the companions that give an isochronous
   endpoint's bytes per service interval */
struct Usb3SsCompanionDesc
{
    UBYTE bLength;              /* bytes of this descriptor: 6 */
    UBYTE bDescriptorType;      /* UDT_SUPERSPEED_EP_COMP */
    UBYTE bMaxBurst;            /* packets per burst minus one, 0 to 15 */
    UBYTE bmAttributes;         /* isochronous: bits 1:0 bursts minus one, bit 7 a SuperSpeedPlus companion follows */
    UBYTE wBytesPerInterval[2]; /* bytes per service interval, little-endian */
};

struct Usb3SspIsoCompanionDesc
{
    UBYTE bLength;               /* bytes of this descriptor: 8 */
    UBYTE bDescriptorType;       /* UDT_SUPERSPEED_ISO_COMP */
    UBYTE wReserved[2];          /* reserved, 0 */
    UBYTE dwBytesPerInterval[4]; /* bytes per service interval, little-endian */
};

#pragma pack()

_Static_assert(sizeof(struct Usb2IadDesc) == 8, "interface association descriptor");
_Static_assert(sizeof(struct Usb2InterfaceDesc) == 9, "interface descriptor");
_Static_assert(sizeof(struct Usb2EndpointDesc) == 7, "endpoint descriptor");
_Static_assert(sizeof(struct Usb3SsCompanionDesc) == 6, "SuperSpeed endpoint companion");
_Static_assert(sizeof(struct Usb3SspIsoCompanionDesc) == 8, "SuperSpeedPlus isochronous companion");

/**
 * uacLe16() - Read a little-endian 16-bit field.
 * @bytes: the field's first byte.
 *
 * Return: the value.
 */
static inline UWORD uacLe16(const UBYTE *bytes)
{
    return (UWORD) (bytes[0] | (bytes[1] << CLS_BYTE_BITS));
}

/**
 * uacLe24() - Read a little-endian 24-bit field, such as a full-speed
 * feedback value (USB 2.0 §5.12.4.2).
 * @bytes: the field's first byte.
 *
 * Return: the value.
 */
static inline ULONG uacLe24(const UBYTE *bytes)
{
    return (ULONG) bytes[0] | ((ULONG) bytes[1] << CLS_BYTE_BITS) | ((ULONG) bytes[2] << (2 * CLS_BYTE_BITS));
}

/**
 * uacLe32() - Read a little-endian 32-bit field.
 * @bytes: the field's first byte.
 *
 * Return: the value.
 */
static inline ULONG uacLe32(const UBYTE *bytes)
{
    return uacLe24(bytes) | ((ULONG) bytes[3] << (3 * CLS_BYTE_BITS));
}

/**
 * uacLe() - Read a little-endian field of 1 to 4 bytes.
 * @bytes: the field's first byte.
 * @size: its width.
 *
 * Return: the value.
 */
static inline ULONG uacLe(const UBYTE *bytes, ULONG size)
{
    ULONG value = 0;

    while(size--)
    {
        value = (value << CLS_BYTE_BITS) | bytes[size];
    }
    return value;
}

/**
 * uacPutLe() - Write a little-endian field of 1 to 4 bytes.
 * @bytes: the field's first byte.
 * @value: the value; what doesn't fit the width is dropped.
 * @size: its width.
 */
static inline void uacPutLe(UBYTE *bytes, ULONG value, ULONG size)
{
    for(ULONG i = 0; i < size; i++)
    {
        bytes[i] = (UBYTE) (value >> (CLS_BYTE_BITS * i));
    }
}

/**
 * uacWord() - Make a word of two bytes. An audio request's wValue holds the
 * control selector high and the channel or mixer control number low, its
 * wIndex the entity ID high and the interface or endpoint low (ADC 2.0
 * §5.2.2, the same in 1.0); a 2.0 status message's words are laid out the
 * same (§6.1).
 * @high: the high byte.
 * @low: the low byte.
 *
 * Return: the word.
 */
static inline UWORD uacWord(UBYTE high, UBYTE low)
{
    return (UWORD) ((high << CLS_BYTE_BITS) | low);
}

/**
 * uacHighByte() - Take a word's high byte.
 * @word: the word.
 *
 * Return: the byte.
 */
static inline UBYTE uacHighByte(UWORD word)
{
    return (UBYTE) (word >> CLS_BYTE_BITS);
}

/**
 * uacLowByte() - Take a word's low byte.
 * @word: the word.
 *
 * Return: the byte.
 */
static inline UBYTE uacLowByte(UWORD word)
{
    return (UBYTE) word;
}

#endif /* UAC_WIRE_H */
