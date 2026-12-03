#ifndef UAC_TYPES_H
#define UAC_TYPES_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: what the small numbers are
 *----------------------------------------------------------------------------
 * Pure. Names for the integers the class keeps and passes around, so that a
 * field or a parameter says what it holds: the device's own numbers (USB 2.0
 * and ADC 2.0), and places in the class's own tables. They are plain
 * typedefs: the compiler treats each as the integer it names, so the name
 * documents and does not check.
 *
 * A place in a table comes in one of two forms. An index counts from 0. A
 * reference (a "Ref" type) is the index + 1, so that 0, which a cleared
 * struct holds, means "none"; UAC_REF() and UAC_INDEX() convert between
 * the two.
 */

#include <exec/types.h>

/* The device's numbers */
typedef UBYTE UacEntityId;          /* an entity's bTerminalID, bUnitID or bClockID, 1 to 255; 0: none */
typedef UBYTE UacInterfaceNumber;   /* an interface's bInterfaceNumber */
typedef UBYTE UacAltSetting;        /* an alternate setting's bAlternateSetting */
typedef UBYTE UacEndpointAddress;   /* bEndpointAddress: the number and the direction bit; 0: none */
typedef UBYTE UacStringIndex;       /* a string descriptor's index (iProduct, iTerminal...); 0: none */
typedef UWORD UacChannel;           /* a control's channel: 0 the master, else from 1; a mixer's: its crosspoint */
typedef UBYTE UacPin;               /* a selector unit's input pin, from 1 */

#define UAC_MASTER_CHANNEL 0        /* the UacChannel of a unit's master control, which acts on every channel */

/* Places in the class's tables */
typedef UWORD UacRowRef;            /* a control: its row in the model's control table and the control cache, + 1 */
typedef UWORD UacClusterRef;        /* a channel cluster in the model's uf_Clusters, + 1 */
typedef UBYTE UacEntityRef;         /* an entity in the model's uf_Entities, + 1 */
typedef UBYTE UacStreamRef;         /* an AudioStreaming interface in the model's uf_Streams, + 1 */
typedef UBYTE UacDomainRef;         /* a clock domain in the clock table, + 1 */
typedef UBYTE UacPairIndex;         /* a pair in the port map, from 0: the AudioIDs' pair field */
typedef UBYTE UacModeIndex;         /* a mode in the port map, from 0 */
typedef UBYTE UacPortIndex;         /* an output or input choice in the port map, from 0 */
typedef UBYTE UacUnitNumber;        /* a binding's unit, 0 to 15: the AudioIDs' unit field */

#define UAC_REF(index)  ((index) + 1)   /* the reference to an index */
#define UAC_INDEX(ref)  ((ref) - 1)     /* the index a reference names; the reference is not 0 */

#endif /* UAC_TYPES_H */
