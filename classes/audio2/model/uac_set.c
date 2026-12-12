/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the descriptor set
 *----------------------------------------------------------------------------
 * Pure lookups in a set: its strings, and the replies recorded while binding.
 */

#include <string.h>

#include "model/uac_set.h"

/**
 * uacSetFindString() - Find a string the set holds.
 * @set: the descriptor set.
 * @index: the string descriptor index.
 *
 * Return: the text, or NULL for index 0 and for an index the set has no text
 * for (a failed fetch, design §4.1).
 */
const char *uacSetFindString(const struct UacDescSet *set, UacStringIndex index)
{
    if(!index)
    {
        return NULL;
    }
    for(ULONG i = 0; i < set->uds_StringCount; i++)
    {
        if(set->uds_Strings[i].ust_Index == index)
        {
            return set->uds_Strings[i].ust_Text;
        }
    }
    return NULL;
}

/**
 * uacSetFindReply() - Find the recorded answer to a class GET.
 * @set: the descriptor set.
 * @request: the bRequest.
 * @value: the wValue.
 * @index: the wIndex.
 *
 * Return: the first reply recorded for that request, or NULL if it was never
 * sent while binding.
 */
const struct UacReply *uacSetFindReply(const struct UacDescSet *set, UBYTE request, UWORD value, UWORD index)
{
    for(ULONG i = 0; i < set->uds_ReplyCount; i++)
    {
        const struct UacReply *reply = &set->uds_Replies[i];

        if((reply->urp_Request == request) && (reply->urp_Value == value) && (reply->urp_Index == index))
        {
            return reply;
        }
    }
    return NULL;
}

/**
 * uacSetAttach() - Point a set's strings and replies at a binding's store,
 * both empty.
 * @set: the set, its header and image gathered.
 * @store: the store.
 */
void uacSetAttach(struct UacDescSet *set, struct UacSetStore *store)
{
    set->uds_Strings = store->uss_Strings;
    set->uds_StringCount = 0;
    set->uds_Replies = store->uss_Replies;
    set->uds_ReplyCount = 0;
    store->uss_TextUsed = 0;
    store->uss_DataUsed = 0;
    store->uss_Lost = 0;
}

/**
 * uacSetAddString() - Add a fetched string to a set, without its trailing
 * blanks: some devices pad their strings to a fixed length, and the blanks
 * would show in mode names and log lines. The caller adds an index once:
 * uacSetFindString() tells whether it is there.
 * @set: the set, attached to @store.
 * @store: the store.
 * @index: the string descriptor index.
 * @text: the text.
 *
 * Return: FALSE for index 0, which no lookup finds, and if the store had no
 * room for it: that is counted as lost.
 */
BOOL uacSetAddString(struct UacDescSet *set, struct UacSetStore *store, UacStringIndex index, const char *text)
{
    if(!index)
    {
        return FALSE;
    }
    ULONG length = strlen(text);

    while(length && (text[length - 1] == ' '))
    {
        length--;
    }
    if((set->uds_StringCount >= UAC_STRING_ROOM) || (store->uss_TextUsed + length + 1 > UAC_STRING_TEXT))
    {
        store->uss_Lost++;
        return FALSE;
    }
    struct UacString *string = &store->uss_Strings[set->uds_StringCount++];
    char *kept = &store->uss_Text[store->uss_TextUsed];

    memcpy(kept, text, length);
    kept[length] = '\0';
    string->ust_Text = kept;
    string->ust_Index = index;
    store->uss_TextUsed += length + 1;
    return TRUE;
}

/**
 * uacSetAddReply() - Record a class GET and its answer (design §5.3).
 * @set: the set, attached to @store.
 * @store: the store.
 * @reply: the request and its answer; its bytes are copied, none for an
 * error.
 *
 * Return: FALSE if the store had no room for it: it is counted as lost.
 */
BOOL uacSetAddReply(struct UacDescSet *set, struct UacSetStore *store, const struct UacReply *reply)
{
    ULONG length = reply->urp_Error ? 0 : reply->urp_Length;

    if((set->uds_ReplyCount >= UAC_REPLY_ROOM) || (store->uss_DataUsed + length > UAC_REPLY_DATA))
    {
        store->uss_Lost++;
        return FALSE;
    }
    struct UacReply *kept = &store->uss_Replies[set->uds_ReplyCount++];

    *kept = *reply;
    kept->urp_Length = (UWORD) length;
    kept->urp_Data = memcpy(&store->uss_Data[store->uss_DataUsed], reply->urp_Data, length);
    store->uss_DataUsed += length;
    return TRUE;
}
