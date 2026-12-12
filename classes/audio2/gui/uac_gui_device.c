/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the device window's Device page
 *----------------------------------------------------------------------------
 * The device summary the class writes (design §15.4), and Save report,
 * which writes the dump with the descriptor set to a file the user picks
 * (design §14.4): what a report of a problem with the device needs.
 */

#include "gui/uac_gui.h"
#include "diag/uac_diag.h"

#include <dos/dos.h>
#include <libraries/asl.h>

#define UAC_GUI_SUMMARY       4096    /* the page's text: the device summary, cut there */
#define UAC_GUI_REPORT_FILE   "usbaudio2-report.txt"  /* the file name the requester offers */
#define UAC_GUI_REPORT_DRAWER "RAM:"                  /* and the drawer */
#define UAC_GUI_REPORT_SLACK  1024    /* room past the size asked for: the counters may grow between the two DUMPs */
#define UAC_GUI_FAULT         80      /* a DOS error's text, as Fault() gives it */
#define UAC_GUI_CANCELLED     (-1)    /* the requester was cancelled, or given no file name */
#define UAC_DOS_VERSION       39      /* dos.library of OS 3.0: AddPart() and Fault() */

/**
 * uacGuiDeviceOpen() - Read the page's text before the page is built: the
 * device summary (UACDUMPF_SUMMARY), cut at UAC_GUI_SUMMARY.
 * @gui: the device window.
 *
 * Return: FALSE when there is no memory for the text.
 */
BOOL uacGuiDeviceOpen(struct UacGui *gui)
{
    struct UacGuiDevicePage *page = &gui->ug_DevicePage;

    page->ugd_Summary = psdAllocVec(UAC_GUI_SUMMARY);
    if(!page->ugd_Summary)
    {
        return FALSE;
    }
    struct UacDumpArguments dump = { .uda_Buffer = page->ugd_Summary, .uda_Size = UAC_GUI_SUMMARY,
                                     .uda_Flags = UACDUMPF_SUMMARY };
    struct UacCommand command = { UACCMD_DUMP, 0, { .ucd_Dump = dump } };

    page->ugd_Summary[0] = 0;
    uacGuiSend(gui, &command);
    return TRUE;
}

/**
 * uacGuiDevicePage() - Make the Device page: the summary, Save report at
 * the right below it, and under the button the line that says where the
 * last report went, the page's whole width: beside the button a path was
 * cut short.
 * @gui: the device window, its summary read.
 *
 * Return: the page.
 */
Object *uacGuiDevicePage(struct UacGui *gui)
{
    struct UacGuiDevicePage *page = &gui->ug_DevicePage;

    page->ugd_SaveReport = uacGuiButton(gui, UAC_GUI_CENTRE "Save report...");
    return VGroup,
        Child, (IPTR) ListviewObject, MUIA_Listview_Input, FALSE,
            MUIA_Listview_List, (IPTR) FloattextObject, ReadListFrame,
                MUIA_Floattext_Text, (IPTR) page->ugd_Summary, End,
            End,
        Child, (IPTR) HGroup, Child, (IPTR) HSpace(0), Child, (IPTR) page->ugd_SaveReport, End,
        Child, (IPTR) (page->ugd_ReportNote = TextObject, MUIA_Text_SetMin, FALSE, MUIA_Text_Contents, (IPTR) "",
            End),
        End;
}

/**
 * uacGuiDeviceNotify() - Have Save report return its ID.
 * @gui: the device window.
 */
void uacGuiDeviceNotify(struct UacGui *gui)
{
    DoMethod(gui->ug_DevicePage.ugd_SaveReport, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2,
             MUIM_Application_ReturnID, UACI_REPORT);
}

/**
 * uacGuiReportPath() - Ask the user where the report goes: a file requester
 * in save mode, on the window's screen.
 * @gui: the device window.
 * @DOSBase: dos.library, for AddPart().
 * @path: UAC_GUI_PATH bytes, set to the drawer and file chosen.
 *
 * Return: 0 with the path set; UAC_GUI_CANCELLED; or ERROR_LINE_TOO_LONG for
 * a path past UAC_GUI_PATH.
 */
static LONG uacGuiReportPath(struct UacGui *gui, struct Library *DOSBase, char *path)
{
    struct Window *window = NULL;
    struct FileRequester *request;
    struct ClsStrBuf strbuf;
    LONG result = UAC_GUI_CANCELLED;

    get(gui->ug_Window, MUIA_Window_Window, &window);
    request = MUI_AllocAslRequestTags(ASL_FileRequest, ASLFR_TitleText, (IPTR) "Save report",
                                      ASLFR_DoSaveMode, TRUE, ASLFR_Window, (IPTR) window,
                                      ASLFR_InitialDrawer, (IPTR) UAC_GUI_REPORT_DRAWER,
                                      ASLFR_InitialFile, (IPTR) UAC_GUI_REPORT_FILE, TAG_END);
    if(request && MUI_AslRequestTags(request, TAG_END) && request->fr_File[0])
    {
        clsStrBufBegin(&strbuf, path, UAC_GUI_PATH);
        clsStrBufText(&strbuf, (const char *) request->fr_Drawer);
        result = ((strbuf.csb_Needed < UAC_GUI_PATH) && AddPart((STRPTR) path, request->fr_File, UAC_GUI_PATH)) ?
                 0 : ERROR_LINE_TOO_LONG;
    }
    if(request)
    {
        MUI_FreeAslRequest(request);
    }
    return result;
}

/**
 * uacGuiReadReport() - Read the report: the dump with the descriptor set
 * (UACDUMPF_DESCRIPTORS), whose text the host suite can replay as a fixture.
 * The first DUMP asks the size, the second fills a buffer that big and a
 * little more.
 * @gui: the device window.
 * @length: set to the text's length.
 *
 * Return: the text, to be given back with psdFreeVec(); NULL when there is
 * no memory for it.
 */
static char *uacGuiReadReport(struct UacGui *gui, ULONG *length)
{
    struct UacDumpArguments sizing = { .uda_Buffer = NULL, .uda_Size = 0, .uda_Flags = UACDUMPF_DESCRIPTORS };
    struct UacCommand command = { UACCMD_DUMP, 0, { .ucd_Dump = sizing } };
    LONG needed = uacGuiSend(gui, &command);
    ULONG room = (needed > 0) ? (ULONG) needed + UAC_GUI_REPORT_SLACK : 0;
    char *text = room ? psdAllocVec(room) : NULL;

    if(!text)
    {
        return NULL;
    }
    struct UacDumpArguments filling = { .uda_Buffer = text, .uda_Size = room, .uda_Flags = UACDUMPF_DESCRIPTORS };
    struct UacCommand again = { UACCMD_DUMP, 0, { .ucd_Dump = filling } };

    needed = uacGuiSend(gui, &again);
    *length = (needed < 0) ? 0 : ((ULONG) needed < room) ? (ULONG) needed : room - 1;
    return text;
}

/**
 * uacGuiWriteReport() - Write the report to a file, replacing one of its
 * name.
 * @gui: the device window.
 * @DOSBase: dos.library.
 * @path: the file.
 *
 * Return: 0, or the DOS error that stopped it.
 */
static LONG uacGuiWriteReport(struct UacGui *gui, struct Library *DOSBase, const char *path)
{
    ULONG length = 0;
    char *text = uacGuiReadReport(gui, &length);
    BPTR file = text ? Open((STRPTR) path, MODE_NEWFILE) : 0;
    LONG error = !text ? ERROR_NO_FREE_STORE : !file ? IoErr() : 0;

    if(file)
    {
        error = (Write(file, text, (LONG) length) == (LONG) length) ? 0 : IoErr();
        error = (Close(file) || error) ? error : IoErr();
    }
    psdFreeVec(text);
    return error;
}

/**
 * uacGuiReportNote() - Say where the report went, "Saved to
 * RAM:usbaudio2-report.txt", or why it didn't, "Not saved: disk is full".
 * @gui: the device window.
 * @DOSBase: dos.library, for Fault().
 * @path: the file.
 * @error: 0, or the DOS error.
 */
static void uacGuiReportNote(struct UacGui *gui, struct Library *DOSBase, const char *path, LONG error)
{
    struct UacGuiDevicePage *page = &gui->ug_DevicePage;
    char why[UAC_GUI_FAULT];
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, page->ugd_Note, sizeof(page->ugd_Note));
    if(!error)
    {
        clsStrBufText(&strbuf, "Saved to ");
        clsStrBufText(&strbuf, path);
    }
    else
    {
        Fault(error, NULL, (STRPTR) why, sizeof(why));
        clsStrBufText(&strbuf, "Not saved: ");
        clsStrBufText(&strbuf, why);
    }
    set(page->ugd_ReportNote, MUIA_Text_Contents, (IPTR) page->ugd_Note);
}

/**
 * uacGuiSaveReport() - Save report: ask where, write the report there, and
 * say how it went. The application sleeps meanwhile.
 * @gui: the device window.
 */
static void uacGuiSaveReport(struct UacGui *gui)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;
    struct Library *DOSBase = OpenLibrary("dos.library", UAC_DOS_VERSION);
    char path[UAC_GUI_PATH];
    LONG error;

    if(!DOSBase)
    {
        return;
    }
    set(gui->ug_App, MUIA_Application_Sleep, TRUE);
    error = uacGuiReportPath(gui, DOSBase, path);
    if(error != UAC_GUI_CANCELLED)
    {
        error = error ? error : uacGuiWriteReport(gui, DOSBase, path);
        uacGuiReportNote(gui, DOSBase, path, error);
    }
    set(gui->ug_App, MUIA_Application_Sleep, FALSE);
    CloseLibrary(DOSBase);
}

/**
 * uacGuiDeviceReturned() - Act on the Device page's ID: Save report.
 * @gui: the device window.
 * @id: the ID.
 *
 * Return: TRUE if it was the page's.
 */
BOOL uacGuiDeviceReturned(struct UacGui *gui, LONG id)
{
    if(id != UACI_REPORT)
    {
        return FALSE;
    }
    uacGuiSaveReport(gui);
    return TRUE;
}

/**
 * uacGuiDeviceFree() - Give back what uacGuiDeviceOpen() allocated.
 * @gui: the window, its application disposed of.
 */
void uacGuiDeviceFree(struct UacGui *gui)
{
    psdFreeVec(gui->ug_DevicePage.ugd_Summary);
}
