#include <sys/obj.h>

#include <sys/objtypes.h>
#include <sys/debug.h>
#include <sys/taskman.h>
#include <sys/objdisplay.h>
#include <sys/rdp.h>
#include <stdint.h>
#include <stddef.h>

extern void port_log(const char *fmt, ...);
extern void port_watchdog_note_gc_context(
	int phase,
	const void *gobj,
	unsigned int gobj_id,
	unsigned int gobj_kind,
	const void *func,
	const void *proc,
	unsigned int proc_kind,
	unsigned int proc_priority);
extern void rollback_crash_log_external(const char *fmt, ...);
extern int rollback_crash_log_is_active(void);

#ifdef PORT
static sb32 gcUnlinkGObjProcessFromPriorityQueueRobust(GObjProcess *gobjproc);

static sb32 gcIsPortDebugFillPtr(const void *ptr)
{
	return (uintptr_t)ptr == (uintptr_t)0xCDCDCDCDCDCDCDCDull;
}

static sb32 gcPortDObjTreeContains(DObj *root_dobj, DObj *target_dobj, u32 *visited_count)
{
	DObj *current_dobj;

	for (current_dobj = root_dobj; (current_dobj != NULL) && (*visited_count < 4096); current_dobj = current_dobj->sib_next)
	{
		(*visited_count)++;

		if (current_dobj == target_dobj)
		{
			return TRUE;
		}
		if ((current_dobj->child != NULL) && (gcPortDObjTreeContains(current_dobj->child, target_dobj, visited_count) != FALSE))
		{
			return TRUE;
		}
		if (current_dobj->sib_next == current_dobj)
		{
			break;
		}
	}
	return FALSE;
}

static sb32 gcPortIsDObjInActiveTree(DObj *target_dobj)
{
	u32 link_id;

	if (target_dobj == NULL)
	{
		return FALSE;
	}
	for (link_id = 0; link_id < GC_COMMON_MAX_LINKS; link_id++)
	{
		u32 visited_gobjs = 0;
		GObj *active_gobj;

		for (active_gobj = gGCCommonLinks[link_id]; (active_gobj != NULL) && (visited_gobjs < 4096); active_gobj = active_gobj->link_next)
		{
			visited_gobjs++;

			if ((active_gobj->obj_kind == nGCCommonAppendDObj) && (active_gobj->obj != NULL))
			{
				u32 visited_dobjs = 0;

				if (gcPortDObjTreeContains(DObjGetStruct(active_gobj), target_dobj, &visited_dobjs) != FALSE)
				{
					return TRUE;
				}
			}
			if (active_gobj->link_next == active_gobj)
			{
				break;
			}
		}
	}
	return FALSE;
}
#endif

// // // // // // // // // // // //
//                               //
//   GLOBAL / STATIC VARIABLES   //
//                               //
// // // // // // // // // // // //

GObjThread *sGCThreadHead;
u32 sGCThreadsActive;
u32 sGCStacksActiveNum;
u32 sGCThreadStackSize;
u32 sUnkUnusedSetup;
GObjThreadStack *sGCThreadStackHead;

void (*sGCProcessFunction)(GObjProcess*);
GObjProcess *sGCProcessHead;
GObjProcess *sGCProcessQueue[6];
u32 sGCProcessesActive;

GObj *gGCCommonLinks[GC_COMMON_MAX_LINKS];
s32 D_80046774_40794;
GObj *sGCCommonLinks[GC_COMMON_MAX_LINKS];
GObj *sGCCommonHead;
GObj *gGCCommonDLLinks[GC_COMMON_MAX_DLLINKS];
GObj *sGCCommonDLLinks[GC_COMMON_MAX_DLLINKS];
s32 sGCCommonsActiveNum;
u16 sGCCommonSize;
s16 sGCCommonsMaxNum;

XObj *sGCMatrixHead;
u32 sGCMatrixesActiveNum;

void (*sGCDrawFuncEject)(DObjVec*);

AObj *sGCAnimHead;
u32 sGCAnimsActiveNum;

MObj *sGCMaterialHead;
u32 sGCMaterialsActive;

DObj *sGCDrawHead;
u32 sGCDrawsActiveNum;
u16 sGCDrawSize;

SObj *sGCSpriteHead;
u32 sGCSpritesActiveNum;
u16 sGCSpriteSize;

CObj *sGCCameraHead;
u32 sGCCamerasActiveNum;
u16 sGCCameraSize;

GObj *gGCCurrentCommon;
GObj *gGCCurrentCamera; // Is this exclusively a camera GObj?
GObj *gGCCurrentDisplay;

GObjProcess *gGCCurrentProcess;
u32 sGCRunStatus;
OSMesg sGCMesgs[1];
OSMesgQueue gGCMesgQueue;

GCGfxLink gGCFrameQueueGfxLinks[64];
u8 D_80046F88[24];

// // // // // // // // // // // //
//                               //
//       INITIALIZED DATA        //
//                               //
// // // // // // // // // // // //

// 0x80038B70
OSId dGCProcessThreadID = 10000000;

// 0x80038B74
s32 dGCCurrentStatus = nGCStatusSystem;

// 0x8003B878
GCPersp dGCPerspDefault = { NULL, 0, 30.0F, 4.0F / 3.0F, 100.0F, 12800.0F, 1.0F };

// 0x8003B984
GCOrtho dGCOrthoDefault = { NULL, -160.0F, 160.0F, -120.0F, 120.0F, 100.0F, 12800.0F, 1.0F };

// 0x8003B8B4
CObjVec dGCCObjVecDefault = { NULL, { 0.0F, 0.0F, 1500.0F }, { 0.0F, 0.0F, 0.0F }, { 0.0F, 1.0F, 0.0F } };

// 0x8003B8DC
GCTranslate dGCTranslateDefault = { NULL, { 0.0F, 0.0F, 0.0F } };

// 0x8003B8EC
GCRotate dGCRotateDefaultAXYZ = { NULL, 0.0F, { 0.0F, 0.0F, 1.0F } };

// 0x8003B900
GCRotate dGCRotateDefaultRpy = { NULL, 0.0F, { 0.0F, 0.0F, 0.0F } };

// 0x8003B914
GCScale dGCScaleDefault = { NULL, { 1.0F, 1.0F, 1.0F } };

#ifdef PORT
GCSetup gPortRollbackGCSetup;
GObjThread *gPortRollbackGObjThreadsPool;
u32 gPortRollbackGObjThreadsNum;
GObjStack *gPortRollbackGObjThreadStacksPool;
u32 gPortRollbackGObjThreadStacksNum;
GObjProcess *gPortRollbackGObjProcessesPool;
u32 gPortRollbackGObjProcessesNum;
GObj *gPortRollbackGObjsPool;
u32 gPortRollbackGObjsNum;
size_t gPortRollbackGObjSize;
XObj *gPortRollbackXObjsPool;
u32 gPortRollbackXObjsNum;
AObj *gPortRollbackAObjsPool;
u32 gPortRollbackAObjsNum;
MObj *gPortRollbackMObjsPool;
u32 gPortRollbackMObjsNum;
DObj *gPortRollbackDObjsPool;
u32 gPortRollbackDObjsNum;
size_t gPortRollbackDObjSize;
SObj *gPortRollbackSObjsPool;
u32 gPortRollbackSObjsNum;
size_t gPortRollbackSObjSize;
CObj *gPortRollbackCObjsPool;
u32 gPortRollbackCObjsNum;
size_t gPortRollbackCObjSize;
#endif

// // // // // // // // // // // //
//                               //
//           FUNCTIONS           //
//                               //
// // // // // // // // // // // //

// 0x800073E0
GObjThread* gcGetGObjThread(void)
{
	GObjThread* gobjthread;

	if (sGCThreadHead == NULL)
	{
		sGCThreadHead = syTaskmanMalloc(sizeof(GObjThread), 0x8);
		sGCThreadHead->next = NULL;
	}

	if (sGCThreadHead == NULL)
	{
		syDebugPrintf("om : couldn't get GObjThread\n");
		while (TRUE);
	}

	gobjthread = sGCThreadHead;
	sGCThreadHead = sGCThreadHead->next;
	sGCThreadsActive++;

	return gobjthread;
}

// 0x8000745C
void gcSetGObjThreadPrevAlloc(GObjThread *gobjthread)
{
	gobjthread->next = sGCThreadHead;
	sGCThreadHead = gobjthread;
	sGCThreadsActive--;
}

// 0x80007488
GObjStack* gcGetGObjStackOfSize(size_t size)
{
	GObjThreadStack *curr, *prev;
	GObjStack *ret;

	curr = sGCThreadStackHead;
	prev = NULL;

	while (curr != NULL)
	{
		if (curr->size == size)
		{
			break;
		}
		prev = curr;
		curr = curr->next;
	}
	if (curr == NULL)
	{
		curr = syTaskmanMalloc(sizeof(GObjThreadStack), 0x4);
		curr->next = NULL;
		curr->stack = NULL;
		curr->size = size;

		if (prev != NULL)
		{
			prev->next = curr;
		}
		else sGCThreadStackHead = curr;
	}

	if (curr->stack != NULL)
	{
		ret = curr->stack;
		curr->stack = curr->stack->next;
	}
	else
	{
		ret = syTaskmanMalloc(size + offsetof(GObjStack, stack), 0x8);
		ret->stack_size = size;
	}
	ret->next = NULL;
	sGCStacksActiveNum++;

	return ret;
}

// 0x80007564
GObjStack* gcGetDefaultGObjStack(void)
{
	return gcGetGObjStackOfSize(sGCThreadStackSize);
}

// 0x80007588
void gcEjectGObjStack(GObjStack *gobjstack)
{
	GObjThreadStack *gobjthreadstack = sGCThreadStackHead;

	while (gobjthreadstack != NULL)
	{
		if (gobjthreadstack->size == gobjstack->stack_size)
		{
			break;
		}
		gobjthreadstack = gobjthreadstack->next;
	}
	if (gobjthreadstack == NULL)
	{
		syDebugPrintf("om : Illegal GObjThreadStack Link\n");
		while (TRUE);
	}
	gobjstack->next = gobjthreadstack->stack;
	gobjthreadstack->stack = gobjstack;
	sGCStacksActiveNum--;
}

// 0x80007604
GObjProcess* gcGetGObjProcess(void)
{
	GObjProcess *gobjproc;

	if (sGCProcessHead == NULL)
	{
		sGCProcessHead = syTaskmanMalloc(sizeof(GObjProcess), 4);
		sGCProcessHead->link_next = NULL;
	}

	if (sGCProcessHead == NULL)
	{
		syDebugPrintf("om : couldn't get GObjProcess\n");
		while (TRUE);
	}

	gobjproc = sGCProcessHead;
#ifdef PORT
	if (gobjproc->link_next == gobjproc)
	{
		port_log("SSB64 rollback: gcGetGObjProcess broke self-loop free-list proc=%p parent=%p priority=%u\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj, (unsigned)gobjproc->priority);
		rollback_crash_log_external("SSB64 rollback: gcGetGObjProcess broke self-loop free-list proc=%p parent=%p priority=%u\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj, (unsigned)gobjproc->priority);
		sGCProcessHead = NULL;
	}
	else sGCProcessHead = sGCProcessHead->link_next;
	if (!gcIsPortDebugFillPtr(gobjproc->priority_next) &&
	    !gcIsPortDebugFillPtr(gobjproc->priority_prev) &&
	    ((gobjproc->priority_next != NULL) || (gobjproc->priority_prev != NULL)))
	{
		port_log("SSB64 rollback: gcGetGObjProcess unlinking stale queued proc=%p parent=%p priority=%u next=%p prev=%p\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj, (unsigned)gobjproc->priority,
		         (void*)gobjproc->priority_next, (void*)gobjproc->priority_prev);
		rollback_crash_log_external("SSB64 rollback: gcGetGObjProcess unlinking stale queued proc=%p parent=%p priority=%u next=%p prev=%p\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj, (unsigned)gobjproc->priority,
		         (void*)gobjproc->priority_next, (void*)gobjproc->priority_prev);
		gcUnlinkGObjProcessFromPriorityQueueRobust(gobjproc);
	}
#else
	sGCProcessHead = sGCProcessHead->link_next;
#endif
	gobjproc->link_next = NULL;
	gobjproc->link_prev = NULL;
	gobjproc->priority_next = NULL;
	gobjproc->priority_prev = NULL;
	gobjproc->parent_gobj = NULL;
	sGCProcessesActive++;

	return gobjproc;
}

// 0x80007680
void gcLinkGObjProcess(GObjProcess *gobjproc)
{
	GObj *parent_gobj = gobjproc->parent_gobj;
	s32 link_id = gobjproc->parent_gobj->link_id;
	GObj *prev_gobj = gobjproc->parent_gobj;

	while (TRUE)
	{
		while (prev_gobj != NULL)
		{
			GObjProcess *prev_gobjproc = prev_gobj->gobjproc_tail;

			while (prev_gobjproc != NULL)
			{
				if (prev_gobjproc->priority == gobjproc->priority)
				{
					gobjproc->priority_next = prev_gobjproc->priority_next;
					prev_gobjproc->priority_next = gobjproc;
					gobjproc->priority_prev = prev_gobjproc;

					goto loop_break;
				}
				prev_gobjproc = prev_gobjproc->link_prev;
			}
			prev_gobj = prev_gobj->link_prev;
		}
		if (link_id != 0)
		{
			prev_gobj = sGCCommonLinks[--link_id];
		}
		else
		{
			gobjproc->priority_next = sGCProcessQueue[gobjproc->priority];
			sGCProcessQueue[gobjproc->priority] = gobjproc;
			gobjproc->priority_prev = NULL;
			break;
		}
	}
loop_break:
	if (gobjproc->priority_next != NULL)
	{
		gobjproc->priority_next->priority_prev = gobjproc;
	}
	if (parent_gobj->gobjproc_tail != NULL)
	{
		parent_gobj->gobjproc_tail->link_next = gobjproc;
	}
	else parent_gobj->gobjproc_head = gobjproc;

	gobjproc->link_prev = parent_gobj->gobjproc_tail;
	gobjproc->link_next = NULL;
	parent_gobj->gobjproc_tail = gobjproc;
}

#ifdef PORT
static sb32 gcIsGObjProcessInFreeList(GObjProcess *gobjproc)
{
	GObjProcess *current_gobjproc;
	u32 visited;

	if (gobjproc == NULL)
	{
		return FALSE;
	}
	current_gobjproc = sGCProcessHead;
	for (visited = 0; (current_gobjproc != NULL) && (visited < 4096); visited++)
	{
		if (current_gobjproc == gobjproc)
		{
			return TRUE;
		}
		if (current_gobjproc->link_next == current_gobjproc)
		{
			break;
		}
		current_gobjproc = current_gobjproc->link_next;
	}
	return FALSE;
}

static sb32 gcUnlinkGObjProcessFromPriorityQueueRobust(GObjProcess *gobjproc)
{
	u32 priority;

	for (priority = 0; priority < ARRAY_COUNT(sGCProcessQueue); priority++)
	{
		GObjProcess *prev_gobjproc = NULL;
		GObjProcess *current_gobjproc = sGCProcessQueue[priority];
		u32 visited;

		for (visited = 0; (current_gobjproc != NULL) && (visited < 4096); visited++)
		{
			if (current_gobjproc == gobjproc)
			{
				if (prev_gobjproc != NULL)
				{
					prev_gobjproc->priority_next = current_gobjproc->priority_next;
				}
				else sGCProcessQueue[priority] = current_gobjproc->priority_next;

				if (current_gobjproc->priority_next != NULL)
				{
					current_gobjproc->priority_next->priority_prev = prev_gobjproc;
				}
				current_gobjproc->priority_next = NULL;
				current_gobjproc->priority_prev = NULL;
				return TRUE;
			}
			if (current_gobjproc->priority_next == current_gobjproc)
			{
				break;
			}
			prev_gobjproc = current_gobjproc;
			current_gobjproc = current_gobjproc->priority_next;
		}
	}
	return FALSE;
}
#endif

// 0x80007758
void gcSetGObjProcessPrevAlloc(GObjProcess *gobjproc)
{
#ifdef PORT
	if (gcIsGObjProcessInFreeList(gobjproc) != FALSE)
	{
		port_log("SSB64 rollback: gcSetGObjProcessPrevAlloc ignored duplicate process free-list member proc=%p parent=%p\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj);
		return;
	}
	gobjproc->parent_gobj = NULL;
	gobjproc->priority_next = NULL;
	gobjproc->priority_prev = NULL;
	gobjproc->link_prev = NULL;
#endif
	gobjproc->link_next = sGCProcessHead;
	sGCProcessHead = gobjproc;
	sGCProcessesActive--;
}

#ifdef PORT
static sb32 gcIsGObjLinkedActive(GObj *gobj)
{
	GObj *current_gobj;
	u32 visited;

	if ((gobj == NULL) || (gobj->link_id >= ARRAY_COUNT(gGCCommonLinks)))
	{
		return FALSE;
	}
	current_gobj = gGCCommonLinks[gobj->link_id];
	for (visited = 0; (current_gobj != NULL) && (visited < 4096); visited++)
	{
		if (current_gobj == gobj)
		{
			return TRUE;
		}
		if (current_gobj->link_next == current_gobj)
		{
			break;
		}
		current_gobj = current_gobj->link_next;
	}
	return FALSE;
}

static sb32 gcIsGObjLinkedAnyActiveForPort(GObj *gobj)
{
	GObj *current_gobj;
	u32 link_id;
	u32 visited;

	if (gobj == NULL)
	{
		return FALSE;
	}
	for (link_id = 0; link_id < ARRAY_COUNT(gGCCommonLinks); link_id++)
	{
		current_gobj = gGCCommonLinks[link_id];
		for (visited = 0; (current_gobj != NULL) && (visited < 4096); visited++)
		{
			if (current_gobj == gobj)
			{
				return TRUE;
			}
			if (current_gobj->link_next == current_gobj)
			{
				break;
			}
			current_gobj = current_gobj->link_next;
		}
	}
	return FALSE;
}

static void gcRepairCommonLinkTailForPort(u8 link_id, const char *reason)
{
	GObj *current_gobj;
	GObj *prev_gobj = NULL;
	GObj *last_gobj = NULL;
	u32 visited;

	if (link_id >= ARRAY_COUNT(gGCCommonLinks))
	{
		return;
	}
	current_gobj = gGCCommonLinks[link_id];

	for (visited = 0; (current_gobj != NULL) && (visited < 4096); visited++)
	{
		GObj *next_gobj = current_gobj->link_next;

		if ((current_gobj->link_id != link_id) || (next_gobj == current_gobj))
		{
			port_log("SSB64 rollback: repaired common link %u reason=%s cut current=%p id=%u current_link=%u prev=%p next=%p head=%p old_tail=%p\n",
				(unsigned)link_id,
				reason,
				(void*)current_gobj,
				current_gobj->id,
				(unsigned)current_gobj->link_id,
				(void*)prev_gobj,
				(void*)current_gobj->link_next,
				(void*)gGCCommonLinks[link_id],
				(void*)sGCCommonLinks[link_id]);
			rollback_crash_log_external("SSB64 rollback: repaired common link %u reason=%s cut current=%p id=%u current_link=%u prev=%p next=%p head=%p old_tail=%p\n",
				(unsigned)link_id,
				reason,
				(void*)current_gobj,
				current_gobj->id,
				(unsigned)current_gobj->link_id,
				(void*)prev_gobj,
				(void*)current_gobj->link_next,
				(void*)gGCCommonLinks[link_id],
				(void*)sGCCommonLinks[link_id]);
			if (prev_gobj != NULL)
			{
				prev_gobj->link_next = NULL;
			}
			else gGCCommonLinks[link_id] = NULL;
			break;
		}
		current_gobj->link_prev = prev_gobj;
		last_gobj = current_gobj;
		prev_gobj = current_gobj;
		current_gobj = next_gobj;
	}
	if (visited >= 4096)
	{
		port_log("SSB64 rollback: repaired common link %u reason=%s capped head=%p old_tail=%p last=%p\n",
			(unsigned)link_id,
			reason,
			(void*)gGCCommonLinks[link_id],
			(void*)sGCCommonLinks[link_id],
			(void*)last_gobj);
		rollback_crash_log_external("SSB64 rollback: repaired common link %u reason=%s capped head=%p old_tail=%p last=%p\n",
			(unsigned)link_id,
			reason,
			(void*)gGCCommonLinks[link_id],
			(void*)sGCCommonLinks[link_id],
			(void*)last_gobj);
		if (last_gobj != NULL)
		{
			last_gobj->link_next = NULL;
		}
	}
	if (sGCCommonLinks[link_id] != last_gobj)
	{
		port_log("SSB64 rollback: repaired common link %u reason=%s tail old=%p new=%p head=%p\n",
			(unsigned)link_id,
			reason,
			(void*)sGCCommonLinks[link_id],
			(void*)last_gobj,
			(void*)gGCCommonLinks[link_id]);
		rollback_crash_log_external("SSB64 rollback: repaired common link %u reason=%s tail old=%p new=%p head=%p\n",
			(unsigned)link_id,
			reason,
			(void*)sGCCommonLinks[link_id],
			(void*)last_gobj,
			(void*)gGCCommonLinks[link_id]);
		sGCCommonLinks[link_id] = last_gobj;
	}
}

static sb32 gcForceUnlinkGObjFromActiveLinkForPort(GObj *gobj, u8 link_id, const char *reason)
{
	GObj *prev_gobj = NULL;
	GObj *current_gobj;
	u32 visited;

	if ((gobj == NULL) || (link_id >= ARRAY_COUNT(gGCCommonLinks)))
	{
		return FALSE;
	}
	current_gobj = gGCCommonLinks[link_id];

	for (visited = 0; (current_gobj != NULL) && (visited < 4096); visited++)
	{
		if (current_gobj == gobj)
		{
			GObj *next_gobj = (gobj->link_next == gobj) ? NULL : gobj->link_next;

			port_log("SSB64 rollback: gcForceUnlinkGObjActiveForPort reason=%s gobj=%p id=%u object_link=%u active_link=%u prev=%p next=%p head=%p tail=%p\n",
				reason,
				(void*)gobj,
				gobj->id,
				(unsigned)gobj->link_id,
				(unsigned)link_id,
				(void*)gobj->link_prev,
				(void*)gobj->link_next,
				(void*)gGCCommonLinks[link_id],
				(void*)sGCCommonLinks[link_id]);
			rollback_crash_log_external("SSB64 rollback: gcForceUnlinkGObjActiveForPort reason=%s gobj=%p id=%u object_link=%u active_link=%u prev=%p next=%p head=%p tail=%p\n",
				reason,
				(void*)gobj,
				gobj->id,
				(unsigned)gobj->link_id,
				(unsigned)link_id,
				(void*)gobj->link_prev,
				(void*)gobj->link_next,
				(void*)gGCCommonLinks[link_id],
				(void*)sGCCommonLinks[link_id]);

			if (prev_gobj != NULL)
			{
				prev_gobj->link_next = next_gobj;
			}
			else gGCCommonLinks[link_id] = next_gobj;

			if (next_gobj != NULL)
			{
				next_gobj->link_prev = prev_gobj;
			}
			else sGCCommonLinks[link_id] = prev_gobj;

			gobj->link_next = NULL;
			gobj->link_prev = NULL;
			return TRUE;
		}
		if (current_gobj->link_next == current_gobj)
		{
			break;
		}
		prev_gobj = current_gobj;
		current_gobj = current_gobj->link_next;
	}

	if (gGCCommonLinks[link_id] == gobj)
	{
		gGCCommonLinks[link_id] = NULL;
	}
	if (sGCCommonLinks[link_id] == gobj)
	{
		sGCCommonLinks[link_id] = NULL;
	}
	return FALSE;
}

static void gcForceUnlinkGObjActiveForPort(GObj *gobj, const char *reason)
{
	if ((gobj == NULL) || (gobj->link_id >= ARRAY_COUNT(gGCCommonLinks)))
	{
		return;
	}
	gcForceUnlinkGObjFromActiveLinkForPort(gobj, gobj->link_id, reason);
	gobj->link_next = NULL;
	gobj->link_prev = NULL;
}

static void gcForceUnlinkGObjAllActiveForPort(GObj *gobj, const char *reason)
{
	u32 link_id;
	sb32 did_unlink = FALSE;

	if (gobj == NULL)
	{
		return;
	}
	for (link_id = 0; link_id < ARRAY_COUNT(gGCCommonLinks); link_id++)
	{
		if (gcForceUnlinkGObjFromActiveLinkForPort(gobj, link_id, reason) != FALSE)
		{
			did_unlink = TRUE;
		}
	}
	if (did_unlink != FALSE)
	{
		port_log("SSB64 rollback: gcForceUnlinkGObjAllActiveForPort complete reason=%s gobj=%p id=%u link_id=%u\n",
			reason,
			(void*)gobj,
			gobj->id,
			(unsigned)gobj->link_id);
		rollback_crash_log_external("SSB64 rollback: gcForceUnlinkGObjAllActiveForPort complete reason=%s gobj=%p id=%u link_id=%u\n",
			reason,
			(void*)gobj,
			gobj->id,
			(unsigned)gobj->link_id);
	}
	gobj->link_next = NULL;
	gobj->link_prev = NULL;
}

static sb32 gcDoesProcessBelongToParent(GObjProcess *gobjproc)
{
	GObj *parent_gobj = gobjproc->parent_gobj;
	GObjProcess *current_gobjproc;
	u32 visited;

	if (parent_gobj == NULL)
	{
		return FALSE;
	}
	current_gobjproc = parent_gobj->gobjproc_head;
	for (visited = 0; (current_gobjproc != NULL) && (visited < 4096); visited++)
	{
		if (current_gobjproc == gobjproc)
		{
			return TRUE;
		}
		if (current_gobjproc->link_next == current_gobjproc)
		{
			break;
		}
		current_gobjproc = current_gobjproc->link_next;
	}
	return FALSE;
}
#endif

// 0x80007784
void func_80007784(GObjProcess *gobjproc)
{
	if (gobjproc->priority_prev != NULL)
	{
		gobjproc->priority_prev->priority_next = gobjproc->priority_next;
	}
	else sGCProcessQueue[gobjproc->priority] = gobjproc->priority_next;

	if (gobjproc->priority_next != NULL)
	{
		gobjproc->priority_next->priority_prev = gobjproc->priority_prev;
	}
}

// 0x800077D0
void func_800077D0(GObjProcess *gobjproc)
{
	GObj *gobj = gobjproc->parent_gobj;

	func_80007784(gobjproc);

	if (gobjproc->link_prev != NULL)
	{
		gobjproc->link_prev->link_next = gobjproc->link_next;
	}
	else gobj->gobjproc_head = gobjproc->link_next;

	if (gobjproc->link_next != NULL)
	{
		gobjproc->link_next->link_prev = gobjproc->link_prev;
	}
	else gobj->gobjproc_tail = gobjproc->link_prev;
}

// 0x80007840
GObjProcess* gcGetCurrentGObjProcess(void)
{
	return gGCCurrentProcess;
}

// 0x8000784C
u64* gcGetGObjProcessThreadStack(GObjProcess *gobjproc)
{
	if (gobjproc == NULL)
	{
		gobjproc = gGCCurrentProcess;
	}
	if ((gobjproc != NULL) && (gobjproc->kind == nGCProcessKindThread))
	{
		return gobjproc->exec.gobjthread->stack;
	}
	else return NULL;
}

// 0x800007884
size_t gcGetGObjProcessThreadStackSize(GObjProcess *gobjproc)
{
	if (gobjproc == NULL)
	{
		gobjproc = gGCCurrentProcess;
	}
	if ((gobjproc != NULL) && (gobjproc->kind == nGCProcessKindThread))
	{
		return gobjproc->exec.gobjthread->stack_size;
	}
	else return 0;
}

// 0x800078BC
void gcSetGObjProcessFunction(void (*proc)(GObjProcess*))
{
	sGCProcessFunction = proc;
}

// 0x800078C8
s32 gcGetGObjsActiveNum(void)
{
	GObj *gobj = sGCCommonHead;
	s32 i = 0;

	while (gobj != NULL)
	{
		i++;
		gobj = gobj->link_next;
	}
	return i + sGCCommonsActiveNum;
}

// 0x800078FC
GObj* gcGetGObjSetNextAlloc(void)
{
	GObj *gobj;

	if ((sGCCommonsMaxNum == -1) || (sGCCommonsActiveNum < sGCCommonsMaxNum))
	{
		gobj = sGCCommonHead;

		if (gobj == NULL)
		{
			sGCCommonHead = syTaskmanMalloc(sGCCommonSize, 0x8);
			if (sGCCommonHead == NULL)
			{
				syDebugPrintf("om : couldn't get GObj (size=%d)\n", sGCCommonSize);
				while (TRUE);
			}
			sGCCommonHead->link_next = NULL;
			gobj = sGCCommonHead;
		}
	}
	else return NULL;

	if (gobj == NULL)
	{
		return NULL;
	}
#ifdef PORT
	if (gobj->link_next == gobj)
	{
		port_log("SSB64 rollback: gcGetGObjSetNextAlloc broke self-loop free-list gobj=%p id=%u link_id=%u\n",
		         (void*)gobj, gobj->id, (unsigned)gobj->link_id);
		rollback_crash_log_external("SSB64 rollback: gcGetGObjSetNextAlloc broke self-loop free-list gobj=%p id=%u link_id=%u\n",
		         (void*)gobj, gobj->id, (unsigned)gobj->link_id);
		sGCCommonHead = NULL;
	}
	else sGCCommonHead = gobj->link_next;
#else
	sGCCommonHead = gobj->link_next;
#endif
	sGCCommonsActiveNum++;
#ifdef PORT
	if ((gobj->link_next == gobj) || (gobj->link_prev == gobj) || (gcIsGObjLinkedAnyActiveForPort(gobj) != FALSE))
	{
		gcForceUnlinkGObjAllActiveForPort(gobj, "reuse-from-free-list");
	}
	gobj->link_next = NULL;
	gobj->link_prev = NULL;
#endif

	return gobj;
}

#ifdef PORT
static sb32 gcIsGObjInFreeList(GObj *gobj)
{
	GObj *free_gobj;
	u32 visited;

	if (gobj == NULL)
	{
		return FALSE;
	}
	free_gobj = sGCCommonHead;
	for (visited = 0; (free_gobj != NULL) && (visited < 4096); visited++)
	{
		if (free_gobj == gobj)
		{
			return TRUE;
		}
		if (free_gobj->link_next == free_gobj)
		{
			break;
		}
		free_gobj = free_gobj->link_next;
	}
	return FALSE;
}
#endif

// 0x800079A8
void gcSetGObjPrevAlloc(GObj *gobj)
{
#ifdef PORT
	if (gcIsGObjInFreeList(gobj) != FALSE)
	{
		port_log("SSB64 rollback: gcSetGObjPrevAlloc ignored duplicate free-list member gobj=%p id=%u link_id=%u\n",
		         (void*)gobj, gobj->id, (unsigned)gobj->link_id);
		return;
	}
	if (gcIsGObjLinkedAnyActiveForPort(gobj) != FALSE)
	{
		gcForceUnlinkGObjAllActiveForPort(gobj, "free-while-active");
	}
	gobj->link_prev = NULL;
	gobj->dl_link_next = NULL;
	gobj->dl_link_prev = NULL;
	gobj->dl_link_id = ARRAY_COUNT(gGCCommonDLLinks);
#endif
	gobj->link_next = sGCCommonHead;
	sGCCommonHead = gobj;
	sGCCommonsActiveNum--;
}

// 0x800079D4
void gcLinkGObjAfter(GObj *this_gobj, GObj *link_gobj)
{
#ifdef PORT
	if (this_gobj->link_id >= ARRAY_COUNT(gGCCommonLinks))
	{
		port_log("SSB64 rollback: gcLinkGObjAfter invalid link_id gobj=%p id=%u link_id=%u after=%p\n",
		         (void*)this_gobj, this_gobj->id, (unsigned)this_gobj->link_id, (void*)link_gobj);
		rollback_crash_log_external("SSB64 rollback: gcLinkGObjAfter invalid link_id gobj=%p id=%u link_id=%u after=%p\n",
		         (void*)this_gobj, this_gobj->id, (unsigned)this_gobj->link_id, (void*)link_gobj);
		this_gobj->link_next = NULL;
		this_gobj->link_prev = NULL;
		return;
	}
	if ((link_gobj == this_gobj) || (this_gobj->link_next == this_gobj) || (this_gobj->link_prev == this_gobj) || (gcIsGObjLinkedAnyActiveForPort(this_gobj) != FALSE))
	{
		port_log("SSB64 rollback: gcLinkGObjAfter scrubbing stale link new=%p id=%u link=%u after=%p prev=%p next=%p head=%p tail=%p\n",
			(void*)this_gobj,
			this_gobj->id,
			(unsigned)this_gobj->link_id,
			(void*)link_gobj,
			(void*)this_gobj->link_prev,
			(void*)this_gobj->link_next,
			(void*)gGCCommonLinks[this_gobj->link_id],
			(void*)sGCCommonLinks[this_gobj->link_id]);
		rollback_crash_log_external("SSB64 rollback: gcLinkGObjAfter scrubbing stale link new=%p id=%u link=%u after=%p prev=%p next=%p head=%p tail=%p\n",
			(void*)this_gobj,
			this_gobj->id,
			(unsigned)this_gobj->link_id,
			(void*)link_gobj,
			(void*)this_gobj->link_prev,
			(void*)this_gobj->link_next,
			(void*)gGCCommonLinks[this_gobj->link_id],
			(void*)sGCCommonLinks[this_gobj->link_id]);
		gcForceUnlinkGObjAllActiveForPort(this_gobj, "link-before-insert");
		if (link_gobj == this_gobj)
		{
			link_gobj = NULL;
		}
	}
	if ((link_gobj != NULL) && ((link_gobj->link_id != this_gobj->link_id) || (gcIsGObjLinkedActive(link_gobj) == FALSE)))
	{
		port_log("SSB64 rollback: gcLinkGObjAfter rejected cross-link anchor new=%p id=%u link=%u after=%p after_id=%u after_link=%u after_prev=%p after_next=%p head=%p tail=%p\n",
			(void*)this_gobj,
			this_gobj->id,
			(unsigned)this_gobj->link_id,
			(void*)link_gobj,
			link_gobj->id,
			(unsigned)link_gobj->link_id,
			(void*)link_gobj->link_prev,
			(void*)link_gobj->link_next,
			(void*)gGCCommonLinks[this_gobj->link_id],
			(void*)sGCCommonLinks[this_gobj->link_id]);
		rollback_crash_log_external("SSB64 rollback: gcLinkGObjAfter rejected cross-link anchor new=%p id=%u link=%u after=%p after_id=%u after_link=%u after_prev=%p after_next=%p head=%p tail=%p\n",
			(void*)this_gobj,
			this_gobj->id,
			(unsigned)this_gobj->link_id,
			(void*)link_gobj,
			link_gobj->id,
			(unsigned)link_gobj->link_id,
			(void*)link_gobj->link_prev,
			(void*)link_gobj->link_next,
			(void*)gGCCommonLinks[this_gobj->link_id],
			(void*)sGCCommonLinks[this_gobj->link_id]);
		link_gobj = NULL;
		gcRepairCommonLinkTailForPort(this_gobj->link_id, "cross-link-anchor");
	}
#endif
	this_gobj->link_prev = link_gobj;

	if (link_gobj != NULL)
	{
		this_gobj->link_next = link_gobj->link_next;
		link_gobj->link_next = this_gobj;
	}
	else
	{
		this_gobj->link_next = gGCCommonLinks[this_gobj->link_id];
		gGCCommonLinks[this_gobj->link_id] = this_gobj;
	}
	if (this_gobj->link_next != NULL)
		this_gobj->link_next->link_prev = this_gobj;
	else
		sGCCommonLinks[this_gobj->link_id] = this_gobj;
}

// 0x80007A3C
void gcLinkGObjSPAfter(GObj *this_gobj)
{
	GObj *current_gobj;
#ifdef PORT
	u32 visited = 0;

	if ((this_gobj != NULL) && (this_gobj->link_id < ARRAY_COUNT(gGCCommonLinks)))
	{
		gcRepairCommonLinkTailForPort(this_gobj->link_id, "sp-after-before-walk");
	}
#endif

	current_gobj = sGCCommonLinks[this_gobj->link_id];

	while ((current_gobj != NULL) && (current_gobj->link_priority < this_gobj->link_priority))
	{
#ifdef PORT
		if ((current_gobj->link_prev == current_gobj) || (++visited >= 4096))
		{
			port_log("SSB64 rollback: gcLinkGObjSPAfter broke corrupt prev walk new=%p id=%u link=%u pri=%u current=%p current_id=%u current_pri=%u prev=%p visited=%u\n",
				(void*)this_gobj,
				this_gobj->id,
				(unsigned)this_gobj->link_id,
				(unsigned)this_gobj->link_priority,
				(void*)current_gobj,
				(current_gobj != NULL) ? current_gobj->id : 0,
				(current_gobj != NULL) ? (unsigned)current_gobj->link_priority : 0,
				(current_gobj != NULL) ? (void*)current_gobj->link_prev : NULL,
				(unsigned)visited);
			rollback_crash_log_external("SSB64 rollback: gcLinkGObjSPAfter broke corrupt prev walk new=%p id=%u link=%u pri=%u current=%p current_id=%u current_pri=%u prev=%p visited=%u\n",
				(void*)this_gobj,
				this_gobj->id,
				(unsigned)this_gobj->link_id,
				(unsigned)this_gobj->link_priority,
				(void*)current_gobj,
				(current_gobj != NULL) ? current_gobj->id : 0,
				(current_gobj != NULL) ? (unsigned)current_gobj->link_priority : 0,
				(current_gobj != NULL) ? (void*)current_gobj->link_prev : NULL,
				(unsigned)visited);
			current_gobj = NULL;
			break;
		}
#endif
		current_gobj = current_gobj->link_prev;
	}
	gcLinkGObjAfter(this_gobj, current_gobj);
}

// 0x80007AA8
void gcLinkGObjSPBefore(GObj *this_gobj)
{
	GObj *current_gobj = gGCCommonLinks[this_gobj->link_id];
	GObj *found_gobj;
#ifdef PORT
	u32 visited = 0;
#endif

	while ((current_gobj != NULL) && (this_gobj->link_priority < current_gobj->link_priority))
	{
#ifdef PORT
		if ((current_gobj->link_next == current_gobj) || (++visited >= 4096))
		{
			port_log("SSB64 rollback: gcLinkGObjSPBefore broke corrupt next walk new=%p id=%u link=%u pri=%u current=%p current_id=%u current_pri=%u next=%p visited=%u\n",
				(void*)this_gobj,
				this_gobj->id,
				(unsigned)this_gobj->link_id,
				(unsigned)this_gobj->link_priority,
				(void*)current_gobj,
				(current_gobj != NULL) ? current_gobj->id : 0,
				(current_gobj != NULL) ? (unsigned)current_gobj->link_priority : 0,
				(current_gobj != NULL) ? (void*)current_gobj->link_next : NULL,
				(unsigned)visited);
			rollback_crash_log_external("SSB64 rollback: gcLinkGObjSPBefore broke corrupt next walk new=%p id=%u link=%u pri=%u current=%p current_id=%u current_pri=%u next=%p visited=%u\n",
				(void*)this_gobj,
				this_gobj->id,
				(unsigned)this_gobj->link_id,
				(unsigned)this_gobj->link_priority,
				(void*)current_gobj,
				(current_gobj != NULL) ? current_gobj->id : 0,
				(current_gobj != NULL) ? (unsigned)current_gobj->link_priority : 0,
				(current_gobj != NULL) ? (void*)current_gobj->link_next : NULL,
				(unsigned)visited);
			current_gobj = NULL;
			break;
		}
#endif
		current_gobj = current_gobj->link_next;
	}
	if (current_gobj != NULL)
	{
		found_gobj = current_gobj->link_prev;
	}
	else found_gobj = sGCCommonLinks[this_gobj->link_id];

	gcLinkGObjAfter(this_gobj, found_gobj);
}

// 0x80007B30
void gcRemoveGObjFromLinkedList(GObj *this_gobj)
{
#ifdef PORT
	GObj *prev_gobj = NULL;
	GObj *current_gobj;
	u32 visited;

	if (this_gobj->link_id >= ARRAY_COUNT(gGCCommonLinks))
	{
		port_log("SSB64 rollback: gcRemoveGObjFromLinkedList invalid link_id gobj=%p id=%u link_id=%u\n",
		         (void*)this_gobj, this_gobj->id, (unsigned)this_gobj->link_id);
		this_gobj->link_next = NULL;
		this_gobj->link_prev = NULL;
		return;
	}
	current_gobj = gGCCommonLinks[this_gobj->link_id];

	for (visited = 0; (current_gobj != NULL) && (visited < 4096); visited++)
	{
		if (current_gobj == this_gobj)
		{
			GObj *next_gobj = (this_gobj->link_next == this_gobj) ? NULL : this_gobj->link_next;

			if (prev_gobj != NULL)
			{
				prev_gobj->link_next = next_gobj;
			}
			else gGCCommonLinks[this_gobj->link_id] = next_gobj;

			if (next_gobj != NULL)
			{
				next_gobj->link_prev = prev_gobj;
			}
			else sGCCommonLinks[this_gobj->link_id] = prev_gobj;

			this_gobj->link_next = NULL;
			this_gobj->link_prev = NULL;
			return;
		}
		if (current_gobj->link_next == current_gobj)
		{
			break;
		}
		prev_gobj = current_gobj;
		current_gobj = current_gobj->link_next;
	}
	port_log("SSB64 rollback: gcRemoveGObjFromLinkedList skipped unlinked gobj=%p id=%u link_id=%u next=%p prev=%p\n",
	         (void*)this_gobj, this_gobj->id, (unsigned)this_gobj->link_id,
	         (void*)this_gobj->link_next, (void*)this_gobj->link_prev);
	this_gobj->link_next = NULL;
	this_gobj->link_prev = NULL;
	return;
#endif
	if (this_gobj->link_prev != NULL)
	{
		this_gobj->link_prev->link_next = this_gobj->link_next;
	}
	else gGCCommonLinks[this_gobj->link_id] = this_gobj->link_next;

	if (this_gobj->link_next != NULL)
	{
		this_gobj->link_next->link_prev = this_gobj->link_prev;
	}
	else sGCCommonLinks[this_gobj->link_id] = this_gobj->link_prev;
}

// 0x80007B98
void gcAppendGObjToDLLinkedList(GObj *this_gobj, GObj *dl_link_gobj)
{
	this_gobj->dl_link_prev = dl_link_gobj;

	if (dl_link_gobj != NULL)
	{
		this_gobj->dl_link_next = dl_link_gobj->dl_link_next;
		dl_link_gobj->dl_link_next = this_gobj;
	}
	else
	{
		this_gobj->dl_link_next = gGCCommonDLLinks[this_gobj->dl_link_id];
		gGCCommonDLLinks[this_gobj->dl_link_id] = this_gobj;
	}

	if (this_gobj->dl_link_next != NULL)
	{
		this_gobj->dl_link_next->dl_link_prev = this_gobj;
	}
	else sGCCommonDLLinks[this_gobj->dl_link_id] = this_gobj;
}

// 0x80007C00
void gcDLLinkGObjTail(GObj *this_gobj)
{
	GObj *current_gobj = sGCCommonDLLinks[this_gobj->dl_link_id];

	while ((current_gobj != NULL) && (current_gobj->dl_link_priority < this_gobj->dl_link_priority))
	{
		current_gobj = current_gobj->dl_link_prev;
	}
	gcAppendGObjToDLLinkedList(this_gobj, current_gobj);
}

// 0x80007C6C
void gcDLLinkGObjHead(GObj *this_gobj)
{
	GObj *current_gobj = gGCCommonDLLinks[this_gobj->dl_link_id];
	GObj *found_gobj;

	while ((current_gobj != NULL) && (this_gobj->dl_link_priority < current_gobj->dl_link_priority))
	{
		current_gobj = current_gobj->dl_link_next;
	}
	if (current_gobj != NULL)
	{
		found_gobj = current_gobj->dl_link_prev;
	}
	else found_gobj = sGCCommonDLLinks[this_gobj->dl_link_id];

	gcAppendGObjToDLLinkedList(this_gobj, found_gobj);
}

// 0x80007CF4
void gcRemoveGObjFromDLLinkedList(GObj *this_gobj)
{
	if (this_gobj->dl_link_prev != NULL)
	{
		this_gobj->dl_link_prev->dl_link_next = this_gobj->dl_link_next;
	}
	else gGCCommonDLLinks[this_gobj->dl_link_id] = this_gobj->dl_link_next;

	if (this_gobj->dl_link_next != NULL)
	{
		this_gobj->dl_link_next->dl_link_prev = this_gobj->dl_link_prev;
	}
	else sGCCommonDLLinks[this_gobj->dl_link_id] = this_gobj->dl_link_prev;
}

// 0x80007D5C
XObj* gcGetXObjSetNextAlloc(void)
{
	XObj *xobj;

	if (sGCMatrixHead == NULL)
	{
		sGCMatrixHead = syTaskmanMalloc(sizeof(XObj), 0x8);
		sGCMatrixHead->next = NULL;
	}
	if (sGCMatrixHead == NULL)
	{
		syDebugPrintf("om : couldn't get OMMtx\n");
		while (TRUE);
	}
	xobj = sGCMatrixHead;
	sGCMatrixHead = sGCMatrixHead->next;
	sGCMatrixesActiveNum++;

	return xobj;
}

// 0x80007DD8
void gcSetXObjPrevAlloc(XObj *xobj)
{
	xobj->next = sGCMatrixHead;
	sGCMatrixHead = xobj;
	sGCMatrixesActiveNum--;
}

// 0x80007E04
AObj* gcGetAObjSetNextAlloc(void)
{
	AObj *aobj;

	if (sGCAnimHead == NULL)
	{
		sGCAnimHead = syTaskmanMalloc(sizeof(AObj), 0x4);

		sGCAnimHead->next = NULL;
	}
	if (sGCAnimHead == NULL)
	{
		syDebugPrintf("om : couldn't get AObj\n");
		while (TRUE);
	}
	aobj = sGCAnimHead;
	sGCAnimHead = sGCAnimHead->next;
	sGCAnimsActiveNum++;

	return aobj;
}

// 0x80007E80
void gcAppendAObjToDObj(DObj *dobj, AObj *aobj)
{
	aobj->next = dobj->aobj;
	dobj->aobj = aobj;
}

// 0x80007E90
void gcAppendAObjToMObj(MObj *mobj, AObj *aobj)
{
	aobj->next = mobj->aobj;
	mobj->aobj = aobj;
}

// 0x80007EA0
void gcAppendAObjToCamera(CObj *cobj, AObj *aobj)
{
	aobj->next = cobj->aobj;
	cobj->aobj = aobj;
}

// 0x80007EB0
void gcSetAObjPrevAlloc(AObj *aobj)
{
	aobj->next = sGCAnimHead;
	sGCAnimsActiveNum--;
	sGCAnimHead = aobj;
}

// 0x80007EDC
MObj* gcGetMObjSetNextAlloc(void)
{
	MObj *mobj;

	if (sGCMaterialHead == NULL)
	{
		sGCMaterialHead = syTaskmanMalloc(sizeof(MObj), 0x4);
		sGCMaterialHead->next = NULL;
	}

	if (sGCMaterialHead == NULL)
	{
		syDebugPrintf("om : couldn't get MObj\n");
		while (TRUE);
	}

	mobj = sGCMaterialHead;
	sGCMaterialHead = sGCMaterialHead->next;
	sGCMaterialsActive++;

	return mobj;
}

// 0x80007F58
void gcSetMObjPrevAlloc(MObj *mobj)
{
	mobj->next = sGCMaterialHead;
	sGCMaterialsActive--;
	sGCMaterialHead = mobj;
}

// 0x80007F84
DObj* gcGetDObjSetNextAlloc(void)
{
	DObj *dobj;

#ifdef PORT
	while ((sGCDrawHead != NULL) && (gcPortIsDObjInActiveTree(sGCDrawHead) != FALSE))
	{
		DObj *skipped_dobj = sGCDrawHead;

		if (rollback_crash_log_is_active() != 0)
		{
			rollback_crash_log_external("DOBJ alloc skip-active d=%p next=%p pg=%p par=%p ch=%p\n",
				(void*)skipped_dobj,
				(void*)skipped_dobj->alloc_free,
				(void*)skipped_dobj->parent_gobj,
				(void*)skipped_dobj->parent,
				(void*)skipped_dobj->child);
		}
		sGCDrawHead = skipped_dobj->alloc_free;
		if (sGCDrawHead == skipped_dobj)
		{
			sGCDrawHead = NULL;
		}
	}
#endif
	if (sGCDrawHead == NULL)
	{
		sGCDrawHead = syTaskmanMalloc(sGCDrawSize, 0x8);

		sGCDrawHead->alloc_free = NULL;
	}
	if (sGCDrawHead == NULL)
	{
		syDebugPrintf("om : couldn't get DObj\n");
		while (TRUE);
	}
	dobj = sGCDrawHead;
	sGCDrawHead = sGCDrawHead->alloc_free;
	sGCDrawsActiveNum++;

	return dobj;
}

// 0x80008004
void gcSetDObjPrevAlloc(DObj *dobj)
{
	dobj->alloc_free = sGCDrawHead;
	sGCDrawsActiveNum--;
	sGCDrawHead = dobj;
}

// 0x80008030
SObj* gcGetSObjSetNextAlloc(void)
{
	SObj *sobj;

	if (sGCSpriteHead == NULL)
	{
		sGCSpriteHead = syTaskmanMalloc(sGCSpriteSize, 0x8);
		sGCSpriteHead->alloc_free = NULL;
	}
	if (sGCSpriteHead == NULL)
	{
		syDebugPrintf("om : couldn't get SObj\n");
		while (TRUE);
	}
	sobj = sGCSpriteHead;
	sGCSpriteHead = sGCSpriteHead->alloc_free;
	sGCSpritesActiveNum++;

	return sobj;
}

// 0x800080B0
void gcSetSObjPrevAlloc(SObj *sobj)
{
	sobj->alloc_free = sGCSpriteHead;
	sGCSpritesActiveNum--;
	sGCSpriteHead = sobj;
}

// 0x800080DC
CObj *gcGetCObjSetNextAlloc(void)
{
	CObj *cobj;

	if (sGCCameraHead == NULL)
	{
		sGCCameraHead = syTaskmanMalloc(sGCCameraSize, 0x8);
		sGCCameraHead->next = NULL;
	}

	if (sGCCameraHead == NULL)
	{
		syDebugPrintf("om : couldn't get Camera\n");
		while (TRUE);
	}

	cobj = sGCCameraHead;
	sGCCameraHead = sGCCameraHead->next;
	sGCCamerasActiveNum++;

	return cobj;
}

// 0x8000815C
void gcSetCObjPrevAlloc(CObj *cobj)
{
	cobj->next = sGCCameraHead;
	sGCCamerasActiveNum--;
	sGCCameraHead = cobj;
}

// 0x80008188
GObjProcess* gcAddGObjProcess(GObj *gobj, void (*proc)(GObj*), u8 kind, u32 priority)
{
	GObjStack *gobjstack;
	GObjThread *gobjthread;
	GObjProcess *gobjproc;

	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	gobjproc = gcGetGObjProcess();

#ifdef PORT
	if (priority >= ARRAY_COUNT(sGCProcessQueue))
	{
		port_log("SSB64 rollback: gcAddGObjProcess clamped bad priority gobj=%p id=%u kind=%u obj_kind=%u proc=%p proc_kind=%u priority=%u\n",
		         (void*)gobj,
		         (gobj != NULL) ? gobj->id : 0,
		         (gobj != NULL) ? (unsigned)gobj->link_id : 0,
		         (gobj != NULL) ? (unsigned)gobj->obj_kind : 0,
		         (void*)proc,
		         (unsigned)kind,
		         (unsigned)priority);
		rollback_crash_log_external("SSB64 rollback: gcAddGObjProcess clamped bad priority gobj=%p id=%u link_id=%u obj_kind=%u proc=%p proc_kind=%u priority=%u\n",
		         (void*)gobj,
		         (gobj != NULL) ? gobj->id : 0,
		         (gobj != NULL) ? (unsigned)gobj->link_id : 0,
		         (gobj != NULL) ? (unsigned)gobj->obj_kind : 0,
		         (void*)proc,
		         (unsigned)kind,
		         (unsigned)priority);
		priority = ARRAY_COUNT(sGCProcessQueue) - 1;
	}
#else
	if (priority >= 6)
	{
		syDebugPrintf("om : GObjProcess's priority is bad value\n");
		while (TRUE);
	}
#endif
	gobjproc->priority = priority;
	gobjproc->kind = kind;
	gobjproc->is_paused = FALSE;
	gobjproc->parent_gobj = gobj;
	gobjproc->func_id = proc;

	switch (kind)
	{
	case nGCProcessKindThread:
		gobjthread = gcGetGObjThread();
		gobjproc->exec.gobjthread = gobjthread;

		gobjstack = gcGetDefaultGObjStack();
		gobjthread->stack = gobjstack->stack;
		gobjthread->stack_size = sGCThreadStackSize;

		osCreateThread
		(
			&gobjthread->thread,
			dGCProcessThreadID++,
			(void (*)(void*)) proc,
			gobj,
			&gobjthread->stack[sGCThreadStackSize / sizeof(u64)],
			51
		);
		gobjthread->stack[7] = 0xFEDCBA98;

		if (dGCProcessThreadID >= 20000000)
		{
			dGCProcessThreadID = 10000000;
		}
		break;

	case nGCProcessKindFunc:
		gobjproc->exec.func = proc;
		break;
	
	default:
		syDebugPrintf("om : GObjProcess's kind is bad value\n");
		while (TRUE);
	}
	gcLinkGObjProcess(gobjproc);

	return gobjproc;
}

// 0x80008304
GObjProcess* unref_80008304(GObj *gobj, void (*proc)(GObj*), u32 pri, s32 thread_id, u32 stack_size)
{
	GObjProcess *gobjproc;	// s0
	GObjThread* gobjthread; // v1 / sp28
	GObjStack *gobjstack;
	OSId tid;

	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	gobjproc = gcGetGObjProcess();

#ifdef PORT
	if (pri >= ARRAY_COUNT(sGCProcessQueue))
	{
		port_log("SSB64 rollback: unref_80008304 clamped bad priority gobj=%p id=%u link_id=%u obj_kind=%u proc=%p thread_id=%d stack=%u priority=%u\n",
		         (void*)gobj,
		         (gobj != NULL) ? gobj->id : 0,
		         (gobj != NULL) ? (unsigned)gobj->link_id : 0,
		         (gobj != NULL) ? (unsigned)gobj->obj_kind : 0,
		         (void*)proc,
		         thread_id,
		         (unsigned)stack_size,
		         (unsigned)pri);
		rollback_crash_log_external("SSB64 rollback: unref_80008304 clamped bad priority gobj=%p id=%u link_id=%u obj_kind=%u proc=%p thread_id=%d stack=%u priority=%u\n",
		         (void*)gobj,
		         (gobj != NULL) ? gobj->id : 0,
		         (gobj != NULL) ? (unsigned)gobj->link_id : 0,
		         (gobj != NULL) ? (unsigned)gobj->obj_kind : 0,
		         (void*)proc,
		         thread_id,
		         (unsigned)stack_size,
		         (unsigned)pri);
		pri = ARRAY_COUNT(sGCProcessQueue) - 1;
	}
#else
	if (pri >= 6)
	{
		syDebugPrintf("om : GObjProcess's priority is bad value\n");
		while (TRUE);
	}
#endif

	gobjproc->priority = pri;
	gobjproc->is_paused = FALSE;
	gobjproc->parent_gobj = gobj;
	gobjproc->func_id = proc;

	gobjproc->exec.gobjthread = gobjthread = gcGetGObjThread();
	gobjproc->kind = nGCProcessKindThread;

	gobjstack = (stack_size == 0) ? gcGetDefaultGObjStack() : gcGetGObjStackOfSize(stack_size);
	gobjthread->stack = gobjstack->stack;
	gobjthread->stack_size = (stack_size == 0) ? sGCThreadStackSize : stack_size;
	tid = (thread_id != -1) ? thread_id : dGCProcessThreadID++;

	osCreateThread
	(
		&gobjthread->thread,
		tid,
		(void (*)(void*)) proc,
		gobj,
		&gobjthread->stack[gobjthread->stack_size / sizeof(u64)],
		51
	);
	gobjthread->stack[7] = 0xFEDCBA98;

	if (dGCProcessThreadID >= 20000000)
	{
		dGCProcessThreadID = 10000000;
	}
	gcLinkGObjProcess(gobjproc);

	return gobjproc;
}

// 0x8000848C
void gcEndGObjProcess(GObjProcess *gobjproc)
{
	GObjStack *gobjstack;

	if ((gobjproc == NULL) || (gobjproc == gGCCurrentProcess))
	{
		sGCRunStatus = 1;

		if ((gGCCurrentProcess != NULL) && (gGCCurrentProcess->kind == nGCProcessKindThread))
		{
			gcSleepCurrentGObjThread(1);
		}
		return;
	}

#ifdef PORT
	if (gcIsGObjProcessInFreeList(gobjproc) != FALSE)
	{
		port_log("SSB64 rollback: gcEndGObjProcess ignored already-free proc=%p parent=%p\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj);
		return;
	}
	if ((gobjproc != gGCCurrentProcess) && (gcDoesProcessBelongToParent(gobjproc) == FALSE))
	{
		port_log("SSB64 rollback: gcEndGObjProcess retiring unowned proc=%p parent=%p next=%p prev=%p\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj,
		         (void*)gobjproc->link_next, (void*)gobjproc->link_prev);
		gcUnlinkGObjProcessFromPriorityQueueRobust(gobjproc);
		gobjproc->parent_gobj = NULL;
		gobjproc->link_next = NULL;
		gobjproc->link_prev = NULL;
		gcSetGObjProcessPrevAlloc(gobjproc);
		return;
	}
#endif
	if (sGCProcessFunction != NULL)
	{
		sGCProcessFunction(gobjproc);
	}
	switch (gobjproc->kind)
	{
	case nGCProcessKindThread:
		osDestroyThread(&gobjproc->exec.gobjthread->thread);
		// cast from stack pointer back to stack node
		gobjstack = (GObjStack*) ((uintptr_t)(gobjproc->exec.gobjthread->stack) - offsetof(GObjStack, stack));
		gcEjectGObjStack(gobjstack);
		gcSetGObjThreadPrevAlloc(gobjproc->exec.gobjthread);
		break;

	case nGCProcessKindFunc: break;
	}

	func_800077D0(gobjproc);
	gcSetGObjProcessPrevAlloc(gobjproc);
}

// 0x8000855C
XObj* gcAddXObjForDObjVar(DObj *dobj, u8 kind, u8 arg2, s32 xobj_id)
{
	uintptr_t csr;
	GCTranslate* translate;
	GCRotate* rotate;
	GCScale* scale;
	XObj *xobj;
	s32 i;

	if (dobj->xobjs_num == ARRAY_COUNT(dobj->xobjs))
	{
		syDebugPrintf("om : couldn\'t add OMMtx for DObj\n");
		while (TRUE);
	}
	if (dobj->vec != NULL)
	{
		csr = (uintptr_t)dobj->vec->data;

		for (i = 0; i < ARRAY_COUNT(dobj->vec->kinds); i++)
		{
			switch (dobj->vec->kinds[i])
			{
			case nGCDrawVectorKindNone: break;

			case nGCDrawVectorKindTranslate:
				translate = (GCTranslate*)csr;
				csr += sizeof(GCTranslate);
				break;

			case nGCDrawVectorKindRotate:
				rotate = (GCRotate*)csr;
				csr += sizeof(GCRotate);
				break;

			case nGCDrawVectorKindScale:
				scale = (GCScale*)csr;
				csr += sizeof(GCScale);
				break;
			}
		}
	}
	for (i = dobj->xobjs_num; i > xobj_id; i--)
	{
		dobj->xobjs[i] = dobj->xobjs[i - 1];
	}
	dobj->xobjs_num++;

	dobj->xobjs[xobj_id] = xobj = gcGetXObjSetNextAlloc();
	xobj->kind = kind;

	switch (kind)
	{
	case nGCMatrixKindTra:
	case 34:
	case 36:
	case 38:
	case 40:
	case 55:
		dobj->translate = dGCTranslateDefault;
		dobj->translate.xobj = xobj;
		break;

	case nGCMatrixKindRotD:
	case nGCMatrixKindRotR:
		dobj->rotate = dGCRotateDefaultAXYZ;
		dobj->rotate.xobj = xobj;
		break;

	case nGCMatrixKindTraRotD:
	case nGCMatrixKindTraRotR:
		dobj->translate = dGCTranslateDefault;
		dobj->rotate = dGCRotateDefaultAXYZ;
		dobj->translate.xobj = xobj;
		dobj->rotate.xobj = xobj;
		break;

	case nGCMatrixKindRotRpyD:
	case nGCMatrixKindRotRpyR:
	case nGCMatrixKindRotPyrR:
		dobj->rotate = dGCRotateDefaultRpy;
		dobj->rotate.xobj = xobj;
		break;

	case nGCMatrixKindTraRotRpyD:
	case nGCMatrixKindTraRotRpyR:
	case nGCMatrixKindTraRotPyrR:
	case 51:
	case 52:
		dobj->translate = dGCTranslateDefault;
		dobj->rotate = dGCRotateDefaultRpy;
		dobj->translate.xobj = xobj;
		dobj->rotate.xobj = xobj;
		break;

	case nGCMatrixKindTraRotRSca:
		dobj->translate = dGCTranslateDefault;
		dobj->rotate = dGCRotateDefaultAXYZ;
		dobj->scale = dGCScaleDefault;
		dobj->translate.xobj = xobj;
		dobj->rotate.xobj = xobj;
		dobj->scale.xobj = xobj;
		break;

	case nGCMatrixKindTraRotRpyRSca:
	case nGCMatrixKindTraRotPyrRSca:
	case 54:
		dobj->translate = dGCTranslateDefault;
		dobj->rotate = dGCRotateDefaultRpy;
		dobj->scale = dGCScaleDefault;
		dobj->translate.xobj = xobj;
		dobj->rotate.xobj = xobj;
		dobj->scale.xobj = xobj;
		break;

	case nGCMatrixKindSca:
	case 43:
	case 44:
	case 47:
	case 48:
	case 49:
	case 50:
	case 53:
		dobj->scale = dGCScaleDefault;
		dobj->scale.xobj = xobj;
		break;

	case 45:
	case 46:
		dobj->rotate = dGCRotateDefaultAXYZ;
		dobj->scale = dGCScaleDefault;
		dobj->rotate.xobj = xobj;
		dobj->scale.xobj = xobj;
		break;

	case nGCMatrixKindVecTra:
		*translate = dGCTranslateDefault;
		translate->xobj = xobj;
		break;

	case nGCMatrixKindVecRotR:
		*rotate = dGCRotateDefaultAXYZ;
		rotate->xobj = xobj;
		break;

	case nGCMatrixKindVecRotRpyR:
		*rotate = dGCRotateDefaultRpy;
		rotate->xobj = xobj;
		break;

	case nGCMatrixKindVecSca:
		*scale = dGCScaleDefault;
		scale->xobj = xobj;
		break;

	case nGCMatrixKindVecTraRotR:
		*translate = dGCTranslateDefault;
		*rotate = dGCRotateDefaultAXYZ;

		translate->xobj = rotate->xobj = xobj;
		break;

	case nGCMatrixKindVecTraRotRSca:
		*translate = dGCTranslateDefault;
		*rotate = dGCRotateDefaultAXYZ;
		*scale = dGCScaleDefault;

		translate->xobj = rotate->xobj = scale->xobj = xobj;
		break;

	case nGCMatrixKindVecTraRotRpyR:
		*translate = dGCTranslateDefault;
		*rotate = dGCRotateDefaultRpy;

		translate->xobj = rotate->xobj = xobj;
		break;

	case nGCMatrixKindVecTraRotRpyRSca:
		*translate = dGCTranslateDefault;
		*rotate = dGCRotateDefaultRpy;
		*scale = dGCScaleDefault;

		translate->xobj = rotate->xobj = scale->xobj = xobj;
		break;

	case 1:
	case 17: break;
	}
	xobj->unk05 = arg2;

	return xobj;
}

// 0x80008CC0
// This actually returns gcAddXObjForDObjVar, see https://decomp.me/scratch/nIQ4X
XObj* gcAddXObjForDObjFixed(DObj *dobj, u8 kind, u8 arg2)
{
	return gcAddXObjForDObjVar(dobj, kind, arg2, dobj->xobjs_num);
}

// 0x80008CF0
XObj* gcAddXObjForCamera(CObj *cobj, u8 kind, u8 arg2)
{
	XObj *xobj;

	if (cobj->xobjs_num == ARRAY_COUNT(cobj->xobjs))
	{
		syDebugPrintf("om : couldn't add OMMtx for Camera\n");
		while (TRUE);
	}
	xobj = gcGetXObjSetNextAlloc();

	cobj->xobjs[cobj->xobjs_num] = xobj;
	cobj->xobjs_num++;

	xobj->kind = kind;

	switch (kind)
	{
	case nGCMatrixKindPerspFastF:
	case nGCMatrixKindPerspF:
		cobj->projection.persp = dGCPerspDefault;
		cobj->projection.persp.xobj = xobj;
		break;

	case nGCMatrixKindOrtho:
		cobj->projection.ortho = dGCOrthoDefault;
		cobj->projection.ortho.xobj = xobj;
		break;

	case 6:
	case 7:
	case 8:
	case 9:
	case 10:
	case 11:
	case 12:
	case 13:
	case 14:
	case 15:
	case 16:
	case 17:
		cobj->vec = dGCCObjVecDefault;
		cobj->vec.xobj = xobj;
		break;

	case 1:
	case 2: break;
	}
	xobj->unk05 = arg2;

	return xobj;
}

// 0x80008E78
AObj* gcAddAObjForDObj(DObj *dobj, u8 track)
{
	AObj *aobj = gcGetAObjSetNextAlloc();

	aobj->track = track;
	aobj->kind = nGCAnimKindNone;
	aobj->interpolate = NULL;
	aobj->rate_target = 0.0F;
	aobj->rate_base = 0.0F;
	aobj->value_target = 0.0F;
	aobj->value_base = 0.0F;
	aobj->length = 0.0F;
	aobj->length_invert = 1.0F;

	gcAppendAObjToDObj(dobj, aobj);

	return aobj;
}

// 0x80008EE4
void gcRemoveAObjFromDObj(DObj *dobj)
{
	AObj *current_aobj;
	AObj *next_aobj;

	current_aobj = dobj->aobj;

	while (current_aobj != NULL)
	{
		next_aobj = current_aobj->next;
		gcSetAObjPrevAlloc(current_aobj);
		current_aobj = next_aobj;
	}
	dobj->aobj = NULL;
	dobj->anim_wait = AOBJ_ANIM_NULL;
}

// 0x80008F44
AObj* gcAddAObjForMObj(MObj *mobj, u8 track)
{
	AObj *aobj = gcGetAObjSetNextAlloc();

	aobj->track = track;
	aobj->kind = nGCAnimKindNone;
	aobj->interpolate = NULL;
	aobj->rate_target = 0.0F;
	aobj->rate_base = 0.0F;
	aobj->value_target = 0.0F;
	aobj->value_base = 0.0F;
	aobj->length = 0.0F;
	aobj->length_invert = 1.0F;

	gcAppendAObjToMObj(mobj, aobj);

	return aobj;
}

// 0x80008FB0
// free struct AObj list at unk90
void gcRemoveAObjFromMObj(MObj *mobj)
{
	AObj *current_aobj;
	AObj *next_aobj;

	current_aobj = mobj->aobj;

	while (current_aobj != NULL)
	{
		next_aobj = current_aobj->next;
		gcSetAObjPrevAlloc(current_aobj);
		current_aobj = next_aobj;
	}
	mobj->aobj = NULL;
	mobj->anim_wait = AOBJ_ANIM_NULL;
}

// 0x80009010
AObj* gcAddAObjForCamera(CObj *cobj, u8 track)
{
	AObj *aobj = gcGetAObjSetNextAlloc();

	aobj->track = track;
	aobj->kind = nGCAnimKindNone;
	aobj->interpolate = NULL;
	aobj->rate_target = 0.0F;
	aobj->rate_base = 0.0F;
	aobj->value_target = 0.0F;
	aobj->value_base = 0.0F;
	aobj->length = 0.0F;
	aobj->length_invert = 1.0F;

	gcAppendAObjToCamera(cobj, aobj);

	return aobj;
}

// 0x8000907C
void gcRemoveAObjFromCamera(CObj *cobj)
{
	AObj *current_aobj;
	AObj *next_aobj;

	current_aobj = cobj->aobj;

	while (current_aobj != NULL)
	{
		next_aobj = current_aobj->next;
		gcSetAObjPrevAlloc(current_aobj);
		current_aobj = next_aobj;
	}
	cobj->aobj = NULL;
	cobj->anim_wait = AOBJ_ANIM_NULL;
}

// 0x800090DC
MObj* gcAddMObjForDObj(DObj *dobj, MObjSub* mobjsub)
{
	MObj *mobj = gcGetMObjSetNextAlloc();

	if (dobj->mobj != NULL)
	{
		MObj *current_mobj = dobj->mobj->next;
		MObj *prior_mobj = dobj->mobj;

		while (current_mobj != NULL)
		{
			prior_mobj = current_mobj;
			current_mobj = current_mobj->next;
		}
		prior_mobj->next = mobj;
	}
	else dobj->mobj = mobj;

	mobj->next = NULL;
	mobj->lfrac = mobjsub->prim_l / 255.0F;
	mobj->sub = *mobjsub;

	mobj->sub.unk24 = mobjsub->trau;
	mobj->sub.unk28 = mobjsub->scau;
	mobj->texture_id_curr = 0;
	mobj->texture_id_next = 0;
	mobj->palette_id = 0;
	mobj->aobj = NULL;
	mobj->matanim_joint.event32 = NULL;
	mobj->anim_wait = AOBJ_ANIM_NULL;
	mobj->anim_speed = 1.0F;
	mobj->anim_frame = 0.0F;

	return mobj;
}

// 0x800091F4
void gcRemoveMObjAll(DObj *dobj)
{
	MObj *current_mobj;
	MObj *next_mobj;
	AObj *current_aobj;
	AObj *next_aobj;

	current_mobj = dobj->mobj;

	while (current_mobj != NULL)
	{
		current_aobj = current_mobj->aobj;

		while (current_aobj != NULL)
		{
			next_aobj = current_aobj->next;
			gcSetAObjPrevAlloc(current_aobj);
			current_aobj = next_aobj;
		}
		next_mobj = current_mobj->next;
		gcSetMObjPrevAlloc(current_mobj);
		current_mobj = next_mobj;
	}
	dobj->mobj = NULL;
}

// 0x8000926C
void gcInitDObj(DObj *dobj)
{
	s32 i;

	dobj->vec = NULL;
	dobj->flags = DOBJ_FLAG_NONE;
	dobj->is_anim_root = FALSE;
	dobj->xobjs_num = 0;

	for (i = 0; i < ARRAY_COUNT(dobj->xobjs); i++)
	{
		dobj->xobjs[i] = NULL;
	}
	dobj->aobj = NULL;
	dobj->anim_joint.event32 = NULL;
	dobj->anim_wait = AOBJ_ANIM_NULL;
	dobj->anim_speed = 1.0F;
	dobj->anim_frame = 0.0F;
	dobj->mobj = NULL;
	dobj->user_data.p = NULL;
}

// 0x800092D0
DObj* gcAddDObjForGObj(GObj *gobj, void *dvar)
{
	DObj *new_dobj, *current_dobj;

	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	new_dobj = gcGetDObjSetNextAlloc();

	if (gobj->obj != NULL)
	{
		current_dobj = DObjGetStruct(gobj);

		while (current_dobj->sib_next != NULL)
		{
			current_dobj = current_dobj->sib_next;
		}
		current_dobj->sib_next = new_dobj;
		new_dobj->sib_prev = current_dobj;
	}
	else
	{
		gobj->obj_kind = nGCCommonAppendDObj;
		gobj->obj = new_dobj;
		new_dobj->sib_prev = NULL;
	}
	new_dobj->parent_gobj = gobj;
	new_dobj->parent = DOBJ_PARENT_NULL;
	new_dobj->sib_next = NULL;
	new_dobj->child = NULL;
	new_dobj->dv = dvar;

	gcInitDObj(new_dobj);

	return new_dobj;
}

// 0x80009380
DObj* gcAddSiblingForDObj(DObj *dobj, void *dvar)
{
	DObj *new_dobj = gcGetDObjSetNextAlloc();

	if (dobj->sib_next != NULL)
	{
		dobj->sib_next->sib_prev = new_dobj;
	}
	new_dobj->sib_prev = dobj;
	new_dobj->sib_next = dobj->sib_next;
	dobj->sib_next = new_dobj;
	new_dobj->parent_gobj = dobj->parent_gobj;
	new_dobj->parent = dobj->parent;

	new_dobj->child = NULL;
	new_dobj->dv = dvar;

	gcInitDObj(new_dobj);

	return new_dobj;
}

// 0x800093F4
DObj* gcAddChildForDObj(DObj *dobj, void *dvar)
{
	DObj *new_dobj = gcGetDObjSetNextAlloc();
	DObj *current_dobj;

	if (dobj->child != NULL)
	{
		current_dobj = dobj->child;

		while (current_dobj->sib_next != NULL)
		{
			current_dobj = current_dobj->sib_next;
		}
		current_dobj->sib_next = new_dobj;
		new_dobj->sib_prev = current_dobj;
	}
	else
	{
		dobj->child = new_dobj;
		new_dobj->sib_prev = NULL;
	}
	new_dobj->parent_gobj = dobj->parent_gobj;
	new_dobj->parent = dobj;
	new_dobj->child = NULL;
	new_dobj->sib_next = NULL;
	new_dobj->dv = dvar;

	gcInitDObj(new_dobj);

	return new_dobj;
}

// 0x8000948C
// drop_dobj, cleanup_dobj, gcSetDObjPrevAlloc?
void gcEjectDObj(DObj *dobj)
{
	s32 i;
	AObj *current_aobj, *next_aobj;
	MObj *current_mobj, *next_mobj;
#ifdef PORT
	u32 child_eject_count = 0;
	u32 aobj_eject_count;
	u32 mobj_eject_count;
	u32 mobj_aobj_eject_count;
#endif

	while (dobj->child != NULL)
	{
#ifdef PORT
		DObj *child_dobj = dobj->child;

		if ((++child_eject_count > 512) || (child_dobj == dobj))
		{
			port_log("SSB64 rollback: gcEjectDObj child loop capped dobj=%p child=%p parent=%p parent_gobj=%p\n",
			         (void*)dobj,
			         (void*)child_dobj,
			         (void*)dobj->parent,
			         (void*)dobj->parent_gobj);
			if (rollback_crash_log_is_active() != 0)
			{
				rollback_crash_log_external("DOBJ eject child-cap d=%p ch=%p par=%p pg=%p\n",
				                            (void*)dobj,
				                            (void*)child_dobj,
				                            (void*)dobj->parent,
				                            (void*)dobj->parent_gobj);
			}
			dobj->child = NULL;
			break;
		}
		if (child_dobj->parent != dobj)
		{
			port_log("SSB64 rollback: gcEjectDObj child parent mismatch dobj=%p child=%p child_parent=%p parent_gobj=%p\n",
			         (void*)dobj,
			         (void*)child_dobj,
			         (void*)child_dobj->parent,
			         (void*)child_dobj->parent_gobj);
			if (rollback_crash_log_is_active() != 0)
			{
				rollback_crash_log_external("DOBJ eject child-par d=%p ch=%p cpar=%p cpg=%p\n",
				                            (void*)dobj,
				                            (void*)child_dobj,
				                            (void*)child_dobj->parent,
				                            (void*)child_dobj->parent_gobj);
			}
			dobj->child = child_dobj->sib_next;
			child_dobj->sib_next = NULL;
			child_dobj->sib_prev = NULL;
			continue;
		}
#endif
		gcEjectDObj(dobj->child);
	}
	if (dobj->parent == (DObj*)1)
	{
		if (dobj == DObjGetStruct(dobj->parent_gobj))
		{
			dobj->parent_gobj->obj = dobj->sib_next;

			if (DObjGetStruct(dobj->parent_gobj) == NULL)
			{
				dobj->parent_gobj->obj_kind = nGCCommonAppendNone;
			}
		}
	}
	else if (dobj == dobj->parent->child)
	{
		dobj->parent->child = dobj->sib_next;
	}
	if (dobj->sib_prev != NULL)
	{
		dobj->sib_prev->sib_next = dobj->sib_next;
	}
	if (dobj->sib_next != NULL)
	{
		dobj->sib_next->sib_prev = dobj->sib_prev;
	}
	for (i = 0; i < ARRAY_COUNT(dobj->xobjs); i++)
	{
		if (dobj->xobjs[i] != NULL)
		{
			gcSetXObjPrevAlloc(dobj->xobjs[i]);
		}
	}
	if ((dobj->vec != NULL) && (sGCDrawFuncEject != NULL))
	{
		sGCDrawFuncEject(dobj->vec);
	}
	current_aobj = dobj->aobj;

#ifdef PORT
	aobj_eject_count = 0;
#endif
	while (current_aobj != NULL)
	{
#ifdef PORT
		if ((++aobj_eject_count > 512) || (current_aobj == current_aobj->next))
		{
			port_log("SSB64 rollback: gcEjectDObj aobj loop capped dobj=%p aobj=%p next=%p parent_gobj=%p\n",
			         (void*)dobj,
			         (void*)current_aobj,
			         (void*)current_aobj->next,
			         (void*)dobj->parent_gobj);
			rollback_crash_log_external("DOBJ eject aobj-cap d=%p a=%p an=%p pg=%p\n",
			                            (void*)dobj,
			                            (void*)current_aobj,
			                            (void*)current_aobj->next,
			                            (void*)dobj->parent_gobj);
			break;
		}
#endif
		next_aobj = current_aobj->next;
		gcSetAObjPrevAlloc(current_aobj);
		current_aobj = next_aobj;
	}
	dobj->aobj = NULL;
	current_mobj = dobj->mobj;

#ifdef PORT
	mobj_eject_count = 0;
#endif
	while (current_mobj != NULL)
	{
#ifdef PORT
		if ((++mobj_eject_count > 256) || (current_mobj == current_mobj->next))
		{
			port_log("SSB64 rollback: gcEjectDObj mobj loop capped dobj=%p mobj=%p next=%p parent_gobj=%p\n",
			         (void*)dobj,
			         (void*)current_mobj,
			         (void*)current_mobj->next,
			         (void*)dobj->parent_gobj);
			rollback_crash_log_external("DOBJ eject mobj-cap d=%p m=%p mn=%p pg=%p\n",
			                            (void*)dobj,
			                            (void*)current_mobj,
			                            (void*)current_mobj->next,
			                            (void*)dobj->parent_gobj);
			break;
		}
#endif
		current_aobj = current_mobj->aobj;

#ifdef PORT
		mobj_aobj_eject_count = 0;
#endif
		while (current_aobj != NULL)
		{
#ifdef PORT
			if ((++mobj_aobj_eject_count > 512) || (current_aobj == current_aobj->next))
			{
				port_log("SSB64 rollback: gcEjectDObj mobj aobj loop capped dobj=%p mobj=%p aobj=%p next=%p parent_gobj=%p\n",
				         (void*)dobj,
				         (void*)current_mobj,
				         (void*)current_aobj,
				         (void*)current_aobj->next,
				         (void*)dobj->parent_gobj);
				rollback_crash_log_external("DOBJ eject maobj-cap d=%p m=%p a=%p an=%p pg=%p\n",
				                            (void*)dobj,
				                            (void*)current_mobj,
				                            (void*)current_aobj,
				                            (void*)current_aobj->next,
				                            (void*)dobj->parent_gobj);
				break;
			}
#endif
			next_aobj = current_aobj->next;
			gcSetAObjPrevAlloc(current_aobj);
			current_aobj = next_aobj;
		}
		current_mobj->aobj = NULL;
		next_mobj = current_mobj->next;
		gcSetMObjPrevAlloc(current_mobj);
		current_mobj = next_mobj;
	}
	dobj->mobj = NULL;

	gcSetDObjPrevAlloc(dobj);
}

// 0x80009614
SObj* gcAddSObjForGObj(GObj *gobj, Sprite *sprite)
{
	SObj *new_sobj;

	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	new_sobj = gcGetSObjSetNextAlloc();

	if (SObjGetStruct(gobj) != NULL)
	{
		SObj *tail_sobj = SObjGetStruct(gobj);

		while (tail_sobj->next != NULL)
		{
			tail_sobj = tail_sobj->next;
		}
		tail_sobj->next = new_sobj;
		new_sobj->prev = tail_sobj;
	}
	else
	{
		gobj->obj_kind = nGCCommonAppendSObj;
		gobj->obj = new_sobj;
		new_sobj->prev = NULL;
	}
	new_sobj->parent_gobj = gobj;
	new_sobj->next = NULL;

	if (sprite != NULL)
	{
		new_sobj->sprite = *sprite;
	}
#ifdef PORT
	else
	{
		/* gcGetSObjSetNextAlloc pulls from the recycled-SObj freelist
		 * with no zero-init, so the embedded Sprite carries whatever the
		 * previous occupant wrote (including `nbitmaps` and `bitmap`
		 * token). Zero it on the NULL-sprite path (e.g. ifcommon.c:1003)
		 * so the next caller's `attr = SP_HIDDEN` is the only field
		 * driving the renderer rather than leaking stale data. */
		bzero(&new_sobj->sprite, sizeof(new_sobj->sprite));
	}
#endif
	new_sobj->user_data.p = NULL;

	return new_sobj;
}

// 0x800096EC
void gcEjectSObj(SObj *sobj)
{
	if (sobj == SObjGetStruct(sobj->parent_gobj))
	{
		sobj->parent_gobj->obj = sobj->next;

		if (SObjGetStruct(sobj->parent_gobj) == NULL)
		{
			sobj->parent_gobj->obj_kind = nGCCommonAppendNone;
		}
	}
	if (sobj->prev != NULL)
	{
		sobj->prev->next = sobj->next;
	}
	if (sobj->next != NULL)
	{
		sobj->next->prev = sobj->prev;
	}
	gcSetSObjPrevAlloc(sobj);
}

CObj* gcAddCameraForGObj(GObj *gobj)
{
	s32 i;
	CObj *new_cobj;

	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	gobj->obj_kind = nGCCommonAppendCamera;

	new_cobj = gcGetCObjSetNextAlloc();
	gobj->obj = new_cobj;
	new_cobj->parent_gobj = gobj;

	syRdpSetDefaultViewport(&new_cobj->viewport);

	new_cobj->xobjs_num = 0;

	for (i = 0; i < ARRAY_COUNT(new_cobj->xobjs); i++)
	{
		new_cobj->xobjs[i] = NULL;
	}
	new_cobj->flags = COBJ_FLAG_NONE;
	new_cobj->color = GPACK_RGBA8888(0x00, 0x00, 0x00, 0x00);
	new_cobj->func_camera = NULL;
	new_cobj->unk_camera_0x8C = 0;

	new_cobj->aobj = NULL;
	new_cobj->camanim_joint.event32 = NULL;

	new_cobj->anim_wait = AOBJ_ANIM_NULL;
	new_cobj->anim_speed = 1.0F;
	new_cobj->anim_frame = 0.0F;

	return new_cobj;
}

// 0x80009810
void gcEjectCamera(CObj *cobj)
{
	GObj *gobj;
	s32 i;
	AObj *current_aobj;
	AObj *next_aobj;

	gobj = cobj->parent_gobj;
	gobj->obj_kind = nGCCommonAppendNone;
	gobj->obj = NULL;

	for (i = 0; i < ARRAY_COUNT(cobj->xobjs); i++)
	{
		if (cobj->xobjs[i] != NULL)
			gcSetXObjPrevAlloc(cobj->xobjs[i]);
	}
	current_aobj = cobj->aobj;

	while (current_aobj != NULL)
	{
		next_aobj = current_aobj->next;
		gcSetAObjPrevAlloc(current_aobj);
		current_aobj = next_aobj;
	}
	gcSetCObjPrevAlloc(cobj);
}

// 0x800098A4
GObj* gcInitGObjCommon(u32 id, void (*func_run)(GObj*), u8 link, u32 priority)
{
	GObj *new_gobj;

	if (link >= ARRAY_COUNT(gGCCommonLinks))
	{
		syDebugPrintf("omGAddCommon() : link num over : link = %d : id = %d\n", link, id);
		while (TRUE);
	}

	new_gobj = gcGetGObjSetNextAlloc();

	if (new_gobj == NULL)
		return NULL;

	new_gobj->id = id;
	new_gobj->link_id = link;
	new_gobj->link_priority = priority;
	new_gobj->link_next = NULL;
	new_gobj->link_prev = NULL;
	new_gobj->func_run = func_run;
	new_gobj->gobjproc_head = NULL;
	new_gobj->gobjproc_tail = NULL;
	new_gobj->gobjscripts_num = 0;
	new_gobj->flags = GOBJ_FLAG_NONE;

	new_gobj->obj_kind = nGCCommonAppendNone;
	new_gobj->obj = NULL;

	new_gobj->dl_link_id = ARRAY_COUNT(gGCCommonDLLinks);
	new_gobj->dl_link_next = NULL;
	new_gobj->dl_link_prev = NULL;
	new_gobj->anim_frame = 0.0F;
	new_gobj->func_anim = NULL;
	new_gobj->user_data.p = NULL;

	return new_gobj;
}

// 0x80009968
GObj* gcMakeGObjSPAfter(u32 id, void (*func_run)(GObj*), u8 link, u32 priority)
{
	GObj *new_gobj = gcInitGObjCommon(id, func_run, link, priority);

	if (new_gobj == NULL)
	{
		return NULL;
	}
	gcLinkGObjSPAfter(new_gobj);

	return new_gobj;
}

// 0x800099A8
GObj* gcMakeGObjSPBefore(u32 id, void (*func_run)(GObj*), u8 link, u32 priority)
{
	GObj *new_gobj = gcInitGObjCommon(id, func_run, link, priority);

	if (new_gobj == NULL)
	{
		return NULL;
	}
	gcLinkGObjSPBefore(new_gobj);

	return new_gobj;
}

// 0x800099E8
GObj* gcMakeGObjAfter(u32 id, void (*func_run)(GObj*), GObj *link_gobj)
{
	GObj *new_gobj = gcInitGObjCommon(id, func_run, link_gobj->link_id, link_gobj->link_priority);

	if (new_gobj == NULL)
	{
		return NULL;
	}
	gcLinkGObjAfter(new_gobj, link_gobj);

	return new_gobj;
}

// 0x80009A34
GObj* gcMakeGObjBefore(u32 id, void (*func_run)(GObj*), GObj *link_gobj)
{
	GObj *new_gobj = gcInitGObjCommon(id, func_run, link_gobj->link_id, link_gobj->link_priority);

	if (new_gobj == NULL)
	{
		return NULL;
	}
	gcLinkGObjAfter(new_gobj, link_gobj->link_prev);

	return new_gobj;
}

void gcEjectGObj(GObj *gobj)
{
	if ((gobj == NULL) || (gobj == gGCCurrentCommon))
	{
		sGCRunStatus = 2;
		return;
	}

#ifdef PORT
	if (gcIsGObjInFreeList(gobj) != FALSE)
	{
		port_log("SSB64 rollback: gcEjectGObj ignored already-free gobj=%p id=%u kind=%u link_id=%u dl_link_id=%u free_next=%p obj=%p\n",
		         (void*)gobj, gobj->id, (unsigned)gobj->obj_kind,
		         (unsigned)gobj->link_id, (unsigned)gobj->dl_link_id,
		         (void*)gobj->link_next, gobj->obj);
		return;
	}
#endif
	/* PORT crash-diag: log eject so we can correlate with a later crash. */
	port_log("SSB64: gcEjectGObj ENTER gobj=%p id=%u kind=%u link_id=%u dl_link_id=%u "
	         "gpr_head=%p obj=%p link_next=%p link_prev=%p\n",
	         (void*)gobj, gobj->id, (unsigned)gobj->obj_kind,
	         (unsigned)gobj->link_id, (unsigned)gobj->dl_link_id,
	         (void*)gobj->gobjproc_head, gobj->obj,
	         (void*)gobj->link_next, (void*)gobj->link_prev);

	gcEndProcessAll(gobj);
#ifdef PORT
	if ((gobj->gobjproc_head != NULL) || (gobj->gobjproc_tail != NULL))
	{
		port_log("SSB64 rollback: gcEjectGObj forced proc clear gobj=%p head=%p tail=%p\n",
		         (void*)gobj, (void*)gobj->gobjproc_head, (void*)gobj->gobjproc_tail);
		gobj->gobjproc_head = NULL;
		gobj->gobjproc_tail = NULL;
	}
#endif

	switch (gobj->obj_kind)
	{
	case nGCCommonAppendDObj: gcRemoveDObjAll(gobj); break;

	case nGCCommonAppendSObj: gcRemoveSObjAll(gobj); break;

	case nGCCommonAppendCamera: gcEjectCamera(CObjGetStruct(gobj)); break;
	}

	if (gobj->dl_link_id != ARRAY_COUNT(gGCCommonDLLinks))
		gcRemoveGObjFromDLLinkedList(gobj);

	gcRemoveGObjFromLinkedList(gobj);
	gcSetGObjPrevAlloc(gobj);

	port_log("SSB64: gcEjectGObj EXIT gobj=%p\n", (void*)gobj);
}

// 0x80009B48
void gcMoveGObjCommon(s32 sw, GObj *this_gobj, u8 link, u32 priority, GObj *other_gobj)
{
	GObjProcess *current_gobjproc;
	GObjProcess *orig_gobjproc;
	GObjProcess *next_gobjproc;

	if (link >= ARRAY_COUNT(gGCCommonLinks))
	{
		syDebugPrintf("omGMoveCommon() : link num over : link = %d : id = %d\n", link, this_gobj->id);

		while (TRUE);
	}

	if (this_gobj == NULL)
		this_gobj = gGCCurrentCommon;

	orig_gobjproc = this_gobj->gobjproc_head;

	this_gobj->gobjproc_head = NULL;
	this_gobj->gobjproc_tail = NULL;

	current_gobjproc = orig_gobjproc;

	while (current_gobjproc != NULL)
	{
		func_80007784(current_gobjproc);
		current_gobjproc = current_gobjproc->link_next;
	}
	gcRemoveGObjFromLinkedList(this_gobj);

	this_gobj->link_id = link;
	this_gobj->link_priority = priority;

	switch (sw)
	{
	case 0: gcLinkGObjSPAfter(this_gobj); break;

	case 1: gcLinkGObjSPBefore(this_gobj); break;

	case 2: gcLinkGObjAfter(this_gobj, other_gobj); break;

	case 3: gcLinkGObjAfter(this_gobj, other_gobj->link_prev); break;
	}

	current_gobjproc = orig_gobjproc;

	while (current_gobjproc != NULL)
	{
		next_gobjproc = current_gobjproc->link_next;
		gcLinkGObjProcess(current_gobjproc);
		current_gobjproc = next_gobjproc;
	}
}

// 0x80009C90
void func_80009C90(GObj *gobj, u8 link, u32 priority) { gcMoveGObjCommon(0, gobj, link, priority, NULL); }

// 0x80009CC8
void func_80009CC8(GObj *gobj, u8 link, u32 priority) { gcMoveGObjCommon(1, gobj, link, priority, NULL); }

// 0x80009D00
void unref_80009D00(GObj *this_gobj, GObj *other_gobj)
{
	gcMoveGObjCommon(2, this_gobj, other_gobj->link_id, other_gobj->link_priority, other_gobj);
}

// 0x80009D3C
void unref_80009D3C(GObj *this_gobj, GObj *other_gobj)
{
	gcMoveGObjCommon(3, this_gobj, other_gobj->link_id, other_gobj->link_priority, other_gobj);
}

// 0x80009D78
void gcLinkGObjDLCommon(GObj *gobj, void (*proc_display)(GObj*), u8 dl_link, u32 dl_order, u32 camera_tag)
{
	if (dl_link >= ARRAY_COUNT(gGCCommonDLLinks) - 1)
	{
		syDebugPrintf("omGLinkObjDLCommon() : dl_link num over : dl_link = %d : id = %d\n", dl_link, gobj->id);
		while (TRUE);
	}

	gobj->dl_link_id = dl_link;
	gobj->dl_link_priority = dl_order;
	gobj->proc_display = proc_display;
	gobj->camera_tag = camera_tag;
	gobj->frame_draw_last = dSYTaskmanFrameCount - 1;
}

// 0x80009DF4
void gcAddGObjDisplay(GObj *gobj, void (*proc_display)(GObj*), u8 dl_link, u32 priority, u32 camera_tag)
{
	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	gcLinkGObjDLCommon(gobj, proc_display, dl_link, priority, camera_tag);
	gcDLLinkGObjTail(gobj);
}

// 0x80009E38
void unref_80009E38(GObj *gobj, void (*proc_display)(GObj*), u8 dl_link, u32 priority, u32 camera_tag)
{
	if (gobj == NULL)
		gobj = gGCCurrentCommon;

	gcLinkGObjDLCommon(gobj, proc_display, dl_link, priority, camera_tag);
	gcDLLinkGObjHead(gobj);
}

// 0x80009E7C
void unref_80009E7C(GObj *this_gobj, void (*proc_display)(GObj*), s32 arg2, GObj *other_gobj)
{
	if (this_gobj == NULL)
		this_gobj = gGCCurrentCommon;

	gcLinkGObjDLCommon(this_gobj, proc_display, other_gobj->dl_link_id, other_gobj->dl_link_priority, arg2);
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj);
}

// 0x80009ED0
void unref_80009ED0(GObj *this_gobj, void (*proc_display)(GObj*), s32 arg2, GObj *other_gobj)
{
	if (this_gobj == NULL)
		this_gobj = gGCCurrentCommon;

	gcLinkGObjDLCommon(this_gobj, proc_display, other_gobj->dl_link_id, other_gobj->dl_link_priority, arg2);
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj->link_prev);
}

// 0x80009F28
void func_80009F28(GObj *gobj, void (*proc_display)(GObj*), u32 priority, u64 arg3, u32 camera_tag)
{
	gobj->dl_link_id = ARRAY_COUNT(gGCCommonDLLinks) - 1;
	gobj->dl_link_priority = priority;
	gobj->proc_display = proc_display;
	gobj->camera_mask = arg3;
	gobj->camera_tag = camera_tag;
	gobj->buffer_mask = 0;
	gobj->frame_draw_last = dSYTaskmanFrameCount - 1;
}

// 0x80009F74
void func_80009F74(GObj *gobj, void (*proc_display)(GObj*), u32 priority, u64 arg3, u32 camera_tag)
{
	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	func_80009F28(gobj, proc_display, priority, arg3, camera_tag);
	gcDLLinkGObjTail(gobj);
}

// 0x80009FC0
void unref_80009FC0(GObj *gobj, void (*proc_display)(GObj*), u32 priority, u64 arg3, u32 camera_tag)
{
	if (gobj == NULL)
	{
		gobj = gGCCurrentCommon;
	}
	func_80009F28(gobj, proc_display, priority, arg3, camera_tag);
	gcDLLinkGObjHead(gobj);
}

// 0x8000A00C
void unref_8000A00C(GObj *this_gobj, void (*proc_display)(GObj*), u64 arg2, s32 arg3, GObj *other_gobj)
{
	if (this_gobj == NULL)
	{
		this_gobj = gGCCurrentCommon;
	}
	func_80009F28(this_gobj, proc_display, other_gobj->dl_link_priority, arg2, arg3);
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj);
}

// 0x8000A06C
void unref_8000A06C(GObj *this_gobj, void (*proc_display)(GObj*), u64 arg2, s32 arg3, GObj *other_gobj)
{
	if (this_gobj == NULL)
	{
		this_gobj = gGCCurrentCommon;
	}
	func_80009F28(this_gobj, proc_display, other_gobj->dl_link_priority, arg2, arg3);
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj->link_prev);
}

// 0x8000A0D0
void gcMoveGObjDL(GObj *gobj, u8 dl_link, u32 priority)
{
	if (dl_link >= ARRAY_COUNT(gGCCommonDLLinks) - 1)
	{
		syDebugPrintf("omGMoveObjDL() : dl_link num over : dl_link = %d : id = %d\n", dl_link, gobj->id);
		while (TRUE);
	}
	gcRemoveGObjFromDLLinkedList(gobj);

	gobj->dl_link_id = dl_link;
	gobj->dl_link_priority = priority;

	gcDLLinkGObjTail(gobj);
}

// 0x8000A14C
void gcMoveGObjDLHead(GObj *gobj, u8 dl_link, u32 priority)
{
	if (dl_link >= ARRAY_COUNT(gGCCommonDLLinks) - 1)
	{
		syDebugPrintf("omGMoveObjDLHead() : dl_link num over : dl_link = %d : id = %d\n", dl_link, gobj->id);
		while (TRUE);
	}
	gcRemoveGObjFromDLLinkedList(gobj);
	
	gobj->dl_link_id = dl_link;
	gobj->dl_link_priority = priority;

	gcDLLinkGObjHead(gobj);
}

// 0x8000A1C8
void unref_8000A1C8(GObj *this_gobj, GObj *other_gobj)
{
	gcRemoveGObjFromDLLinkedList(this_gobj);
	this_gobj->dl_link_id = other_gobj->dl_link_id;
	this_gobj->dl_link_priority = other_gobj->dl_link_priority;
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj);
}

// 0x8000A208
void unref_8000A208(GObj *this_gobj, GObj *other_gobj)
{
	gcRemoveGObjFromDLLinkedList(this_gobj);
	this_gobj->dl_link_id = other_gobj->dl_link_id;
	this_gobj->dl_link_priority = other_gobj->dl_link_priority;
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj->dl_link_prev);
}

// 0x8000A24C
void func_8000A24C(GObj *gobj, u32 priority)
{
	gcRemoveGObjFromDLLinkedList(gobj);
	gobj->dl_link_priority = priority;
	gcDLLinkGObjTail(gobj);
}

// 0x8000A280
void unref_8000A280(GObj *gobj, u32 priority)
{
	gcRemoveGObjFromDLLinkedList(gobj);
	gobj->dl_link_priority = priority;
	gcDLLinkGObjHead(gobj);
}

// 0x8000A2B4
void func_8000A2B4(GObj *this_gobj, GObj *other_gobj)
{
	gcRemoveGObjFromDLLinkedList(this_gobj);
	this_gobj->dl_link_priority = other_gobj->dl_link_priority;
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj);
}

// 0x8000A2EC
void unref_8000A2EC(GObj *this_gobj, GObj *other_gobj)
{
	gcRemoveGObjFromDLLinkedList(this_gobj);
	this_gobj->dl_link_priority = other_gobj->dl_link_priority;
	gcAppendGObjToDLLinkedList(this_gobj, other_gobj->link_prev);
}

// 0x8000A328
void gcSetMaxNumGObj(s32 num)
{
	sGCCommonsMaxNum = num;
}

// 0x8000A334
s16 gcGetMaxNumGObj(void)
{
	return sGCCommonsMaxNum;
}

// 0x8000A340
void gcDrawAll(void)
{
	s32 i;
	s32 frame_count;
	GObj *gobj;
#ifdef PORT
	u32 visited = 0;
#endif

	gGCCurrentCamera = NULL;
	gGCCurrentDisplay = NULL;

	for (i = 0, frame_count = dSYTaskmanFrameCount - 1; i < ARRAY_COUNT(gGCFrameQueueGfxLinks); i++)
	{
		gGCFrameQueueGfxLinks[i].frame = frame_count;
	}
	gobj = gGCCommonDLLinks[ARRAY_COUNT(gGCCommonDLLinks) - 1];

	while (gobj != NULL)
	{
#ifdef PORT
		if (++visited > 4096)
		{
			port_log("SSB64 rollback: gcDrawAll DL traversal limit gobj=%p id=%u dl_link_id=%u next=%p prev=%p\n",
			         (void*)gobj, gobj->id, (unsigned)gobj->dl_link_id,
			         (void*)gobj->dl_link_next, (void*)gobj->dl_link_prev);
			break;
		}
		if (gobj->dl_link_next == gobj)
		{
			port_log("SSB64 rollback: gcDrawAll DL self-loop gobj=%p id=%u dl_link_id=%u prev=%p\n",
			         (void*)gobj, gobj->id, (unsigned)gobj->dl_link_id,
			         (void*)gobj->dl_link_prev);
			gobj->dl_link_next = NULL;
			break;
		}
		if (gcIsGObjInFreeList(gobj) != FALSE)
		{
			port_log("SSB64 rollback: gcDrawAll hit free-list gobj=%p id=%u dl_link_id=%u next=%p prev=%p free_next=%p\n",
			         (void*)gobj, gobj->id, (unsigned)gobj->dl_link_id,
			         (void*)gobj->dl_link_next, (void*)gobj->dl_link_prev,
			         (void*)gobj->link_next);
			if (gobj->dl_link_prev != NULL)
			{
				gobj->dl_link_prev->dl_link_next = NULL;
				sGCCommonDLLinks[gobj->dl_link_id] = gobj->dl_link_prev;
			}
			else
			{
				gGCCommonDLLinks[gobj->dl_link_id] = NULL;
				sGCCommonDLLinks[gobj->dl_link_id] = NULL;
			}
			gobj->dl_link_next = NULL;
			gobj->dl_link_prev = NULL;
			break;
		}
#endif
		if (!(gobj->flags & GOBJ_FLAG_HIDDEN))
		{
			dGCCurrentStatus = nGCStatusCapturing;
			gGCCurrentCamera = gobj;

			gobj->proc_display(gobj);

			dGCCurrentStatus = nGCStatusSystem;
		}
		gobj = gobj->dl_link_next;
	}
}

// 0x8000A40C
GObj* gcRunGObj(GObj *gobj)
{
	GObj *next_gobj;
#ifdef PORT
	GObj *pre_run_next_gobj;
#endif

	dGCCurrentStatus = nGCStatusRunning;
	gGCCurrentCommon = gobj;
#ifdef PORT
	pre_run_next_gobj = gobj->link_next;
	port_watchdog_note_gc_context(1, gobj, gobj->id, gobj->obj_kind, (const void*)gobj->func_run, NULL, 0, 0);
#endif

	gobj->func_run(gobj);

	next_gobj = gobj->link_next;
#ifdef PORT
	if (gcIsGObjInFreeList(gobj) != FALSE)
	{
		port_log("SSB64 rollback: gcRunGObj self-freed gobj=%p id=%u link_id=%u free_next=%p pre_next=%p\n",
		         (void*)gobj, gobj->id, (unsigned)gobj->link_id,
		         (void*)next_gobj, (void*)pre_run_next_gobj);
		rollback_crash_log_external("RUN free g=%p id=%u l=%u fn=%p free_next=%p pre_next=%p\n",
		                            (void*)gobj, gobj->id, (unsigned)gobj->link_id,
		                            (const void*)gobj->func_run, (void*)next_gobj, (void*)pre_run_next_gobj);
		next_gobj = pre_run_next_gobj;
	}
#endif

	gGCCurrentCommon = NULL;
	dGCCurrentStatus = nGCStatusSystem;
#ifdef PORT
	port_watchdog_note_gc_context(0, NULL, 0, 0, NULL, NULL, 0, 0);
#endif

	switch (sGCRunStatus)
	{
	case nGCRunStatusDefault:
		break;

	case nGCRunStatusEject:
		sGCRunStatus = nGCRunStatusDefault;
		gcEjectGObj(gobj);
		break;

	default:
		sGCRunStatus = nGCRunStatusDefault;
		break;
	}
	return next_gobj;
}

// 0x8000A49C
GObjProcess* gcRunGObjProcess(GObjProcess *gobjproc)
{
	GObjProcess *next_gobjproc;

#ifdef PORT
	next_gobjproc = gobjproc->priority_next;
	if (gcIsGObjProcessInFreeList(gobjproc) != FALSE)
	{
		port_log("SSB64 rollback: gcRunGObjProcess skipping queued free proc=%p parent=%p next=%p\n",
		         (void*)gobjproc, (void*)gobjproc->parent_gobj, (void*)next_gobjproc);
		gcUnlinkGObjProcessFromPriorityQueueRobust(gobjproc);
		return next_gobjproc;
	}
	if ((gcIsGObjLinkedActive(gobjproc->parent_gobj) == FALSE) || (gcDoesProcessBelongToParent(gobjproc) == FALSE))
	{
		GObj *parent_gobj = gobjproc->parent_gobj;

		port_log("SSB64 rollback: gcRunGObjProcess retiring zombie proc=%p parent=%p id=%u kind=%u link_id=%u obj=%p head=%p next=%p\n",
		         (void*)gobjproc, (void*)parent_gobj,
		         (parent_gobj != NULL) ? parent_gobj->id : 0,
		         (parent_gobj != NULL) ? parent_gobj->obj_kind : 0,
		         (parent_gobj != NULL) ? parent_gobj->link_id : 0,
		         (parent_gobj != NULL) ? parent_gobj->obj : NULL,
		         (parent_gobj != NULL) ? parent_gobj->gobjproc_head : NULL,
		         (void*)next_gobjproc);
		gcUnlinkGObjProcessFromPriorityQueueRobust(gobjproc);
		if (parent_gobj != NULL)
		{
			if (parent_gobj->gobjproc_head == gobjproc)
			{
				parent_gobj->gobjproc_head = gobjproc->link_next;
			}
			if (parent_gobj->gobjproc_tail == gobjproc)
			{
				parent_gobj->gobjproc_tail = gobjproc->link_prev;
			}
		}
		gobjproc->parent_gobj = NULL;
		gobjproc->link_next = NULL;
		gobjproc->link_prev = NULL;
		if (gcIsGObjProcessInFreeList(gobjproc) == FALSE)
		{
			gcSetGObjProcessPrevAlloc(gobjproc);
		}
		return next_gobjproc;
	}
#endif
	dGCCurrentStatus = nGCStatusProcessing;
	gGCCurrentCommon = gobjproc->parent_gobj;
	gGCCurrentProcess = gobjproc;
#ifdef PORT
	port_watchdog_note_gc_context(
		(gobjproc->kind == nGCProcessKindThread) ? 3 : 2,
		gobjproc->parent_gobj,
		(gobjproc->parent_gobj != NULL) ? gobjproc->parent_gobj->id : 0,
		(gobjproc->parent_gobj != NULL) ? gobjproc->parent_gobj->obj_kind : 0,
		(gobjproc->kind == nGCProcessKindFunc) ? (const void*)gobjproc->exec.func : NULL,
		gobjproc,
		gobjproc->kind,
		gobjproc->priority);
#endif

	switch (gobjproc->kind)
	{
	case nGCProcessKindThread:
		osStartThread(&gobjproc->exec.gobjthread->thread);
#ifdef PORT
		/* If the GObj thread's coroutine ran to completion (entry function
		 * returned) without yielding via gcSleepCurrentGObjThread, no
		 * message was sent to gGCMesgQueue — skip the blocking recv. */
		if (gobjproc->exec.gobjthread->thread.state == OS_STATE_STOPPED)
		{
			break;
		}
#endif
		osRecvMesg(&gGCMesgQueue, NULL, OS_MESG_BLOCK);
		break;

	case nGCProcessKindFunc:
		gobjproc->exec.func(gobjproc->parent_gobj);
		break;
	}
	next_gobjproc = gobjproc->priority_next;

	gGCCurrentCommon = NULL;
	gGCCurrentProcess = NULL;
	dGCCurrentStatus = nGCStatusSystem;
#ifdef PORT
	port_watchdog_note_gc_context(0, NULL, 0, 0, NULL, NULL, 0, 0);
#endif

	switch (sGCRunStatus)
	{
	case nGCRunStatusEject:
		sGCRunStatus = nGCRunStatusDefault;

		while ((next_gobjproc != NULL) && (next_gobjproc->parent_gobj == gobjproc->parent_gobj))
		{
			next_gobjproc = next_gobjproc->priority_next;
		}
		gcEjectGObj(gobjproc->parent_gobj);
		break;

	case nGCRunStatusEnd:
		sGCRunStatus = nGCRunStatusDefault;
		gcEndGObjProcess(gobjproc);
		break;

	case nGCRunStatusDefault:
		break;

	default:
		sGCRunStatus = nGCRunStatusDefault;
		break;
	}
	return next_gobjproc;
}

// 0x8000A5E4
void gcRunAll(void)
{
	s32 i;
	GObj *gobj;
	GObjProcess *gobjproc;
#ifdef PORT
	u32 visited;
#endif

	sGCRunStatus = nGCRunStatusDefault;
	gGCCurrentCommon = NULL;
	gGCCurrentProcess = NULL;

	for (i = 0; i < ARRAY_COUNT(gGCCommonLinks); i++)
	{
		gobj = gGCCommonLinks[i];
#ifdef PORT
		visited = 0;
#endif

		while (gobj != NULL)
		{
#ifdef PORT
			if (++visited > 4096)
			{
				port_log("SSB64 rollback: gcRunAll common traversal limit link=%d gobj=%p id=%u next=%p prev=%p\n",
				         i, (void*)gobj, gobj->id,
				         (void*)gobj->link_next, (void*)gobj->link_prev);
				break;
			}
			if (gobj->link_next == gobj)
			{
				port_log("SSB64 rollback: gcRunAll common self-loop link=%d gobj=%p id=%u prev=%p\n",
				         i, (void*)gobj, gobj->id, (void*)gobj->link_prev);
				gobj->link_next = NULL;
				break;
			}
			if (gcIsGObjInFreeList(gobj) != FALSE)
			{
				port_log("SSB64 rollback: gcRunAll hit free-list common link=%d gobj=%p id=%u next=%p prev=%p\n",
				         i, (void*)gobj, gobj->id,
				         (void*)gobj->link_next, (void*)gobj->link_prev);
				if (gobj->link_prev != NULL)
				{
					gobj->link_prev->link_next = NULL;
					sGCCommonLinks[i] = gobj->link_prev;
				}
				else
				{
					gGCCommonLinks[i] = NULL;
					sGCCommonLinks[i] = NULL;
				}
				gobj->link_next = NULL;
				gobj->link_prev = NULL;
				break;
			}
#endif
			if (!(gobj->flags & GOBJ_FLAG_NORUN) && (gobj->func_run != NULL))
			{
				gobj = gcRunGObj(gobj);
			}
			else gobj = gobj->link_next;
		}
	}
	for (i = ARRAY_COUNT(sGCProcessQueue) - 1; i >= 0; i--)
	{
		gobjproc = sGCProcessQueue[i];
#ifdef PORT
		visited = 0;
#endif

		while (gobjproc != NULL)
		{
#ifdef PORT
			if (++visited > 4096)
			{
				port_log("SSB64 rollback: gcRunAll process traversal limit priority=%d proc=%p parent=%p next=%p prev=%p\n",
				         i, (void*)gobjproc, (void*)gobjproc->parent_gobj,
				         (void*)gobjproc->priority_next, (void*)gobjproc->priority_prev);
				break;
			}
			if (gobjproc->priority_next == gobjproc)
			{
				port_log("SSB64 rollback: gcRunAll process self-loop priority=%d proc=%p parent=%p prev=%p\n",
				         i, (void*)gobjproc, (void*)gobjproc->parent_gobj,
				         (void*)gobjproc->priority_prev);
				gobjproc->priority_next = NULL;
				break;
			}
#endif
			if (gobjproc->is_paused == FALSE)
			{
				gobjproc = gcRunGObjProcess(gobjproc);
			}
			else gobjproc = gobjproc->priority_next;
		}
	}
}

// 0x8000A6E0
void gcSetupObjman(GCSetup *setup)
{
	s32 i;

#ifdef PORT
	gPortRollbackGCSetup = *setup;
	gPortRollbackGObjThreadsPool = setup->gobjthreads;
	gPortRollbackGObjThreadsNum = setup->gobjthreads_num;
	gPortRollbackGObjThreadStacksPool = setup->gobjthreadstacks;
	gPortRollbackGObjThreadStacksNum = setup->gobjthreadstacks_num;
	gPortRollbackGObjProcessesPool = setup->gobjprocs;
	gPortRollbackGObjProcessesNum = setup->gobjprocs_num;
	gPortRollbackGObjsPool = setup->gobjs;
	gPortRollbackGObjsNum = setup->gobjs_num;
	gPortRollbackGObjSize = setup->gobj_size;
	gPortRollbackXObjsPool = setup->xobjs;
	gPortRollbackXObjsNum = setup->xobjs_num;
	gPortRollbackAObjsPool = setup->aobjs;
	gPortRollbackAObjsNum = setup->aobjs_num;
	gPortRollbackMObjsPool = setup->mobjs;
	gPortRollbackMObjsNum = setup->mobjs_num;
	gPortRollbackDObjsPool = setup->dobjs;
	gPortRollbackDObjsNum = setup->dobjs_num;
	gPortRollbackDObjSize = setup->dobj_size;
	gPortRollbackSObjsPool = setup->sobjs;
	gPortRollbackSObjsNum = setup->sobjs_num;
	gPortRollbackSObjSize = setup->sobj_size;
	gPortRollbackCObjsPool = setup->cameras;
	gPortRollbackCObjsNum = setup->cobjs_num;
	gPortRollbackCObjSize = setup->cobj_size;
#endif
	sGCThreadStackSize = setup->gobjthreadstack_size;
	sUnkUnusedSetup = setup->unk_gcsetup_0x14;

	if (setup->gobjthreads_num != 0)
	{
		GObjThread *current_gobjthread;
		sGCThreadHead = current_gobjthread = setup->gobjthreads;

		for (i = 0; i < setup->gobjthreads_num - 1; i++)
		{
			GObjThread *next_gobjthread = current_gobjthread + 1;

			current_gobjthread->next = next_gobjthread;
			current_gobjthread = next_gobjthread;
		}
		current_gobjthread->next = NULL;
	}
	else sGCThreadHead = NULL;

	if ((setup->gobjthreadstacks_num != 0) && (setup->gobjthreadstack_size != 0))
	{
		GObjStack *current_gobjstack;

		sGCThreadStackHead = syTaskmanMalloc(sizeof(GObjThreadStack), 0x4);
		sGCThreadStackHead->next = NULL;
		sGCThreadStackHead->size = sGCThreadStackSize;
		sGCThreadStackHead->stack = current_gobjstack = setup->gobjthreadstacks;

		for (i = 0; i < setup->gobjthreadstacks_num - 1; i++)
		{
			current_gobjstack->next = (GObjStack*) ((uintptr_t)current_gobjstack + sGCThreadStackSize + offsetof(GObjStack, stack));
			current_gobjstack->stack_size = sGCThreadStackSize;
			current_gobjstack = (GObjStack*) ((uintptr_t)current_gobjstack + sGCThreadStackSize + offsetof(GObjStack, stack));
		}
		current_gobjstack->stack_size = sGCThreadStackSize;
		current_gobjstack->next = NULL;
	}
	else sGCThreadStackHead = NULL;

	if (setup->gobjprocs_num != 0)
	{
		GObjProcess *current_gobjproc;
		sGCProcessHead = current_gobjproc = setup->gobjprocs;

		for (i = 0; i < setup->gobjprocs_num - 1; i++)
		{
			GObjProcess *next_gobjproc = current_gobjproc + 1;

			current_gobjproc->link_next = next_gobjproc;
			current_gobjproc = next_gobjproc;
		}
		current_gobjproc->link_next = NULL;
	}
	else sGCProcessHead = NULL;

	for (i = 0; i < ARRAY_COUNT(sGCProcessQueue); i++)
	{
		sGCProcessQueue[i] = NULL;
	}
	if (setup->gobjs_num != 0)
	{
		GObj *current_gobj;
		sGCCommonHead = current_gobj = setup->gobjs;

		for (i = 0; i < setup->gobjs_num - 1; i++)
		{
			current_gobj->link_next = (GObj*) ((uintptr_t)current_gobj + setup->gobj_size);
			current_gobj = current_gobj->link_next;
		}
		current_gobj->link_next = NULL;
	}
	else sGCCommonHead = NULL;

	sGCCommonSize = setup->gobj_size;
	sGCCommonsMaxNum = -1;
	sGCDrawFuncEject = setup->func_eject;

	if (setup->xobjs_num != 0)
	{
		XObj *current_xobj;
		sGCMatrixHead = current_xobj = setup->xobjs;

		for (i = 0; i < setup->xobjs_num - 1; i++)
		{
			XObj *next_xobj = current_xobj + 1;
			current_xobj->next = next_xobj;
			current_xobj = next_xobj;
		}
		current_xobj->next = NULL;
	}
	else sGCMatrixHead = NULL;

	if (setup->aobjs_num != 0)
	{
		AObj *current_aobj;
		sGCAnimHead = current_aobj = setup->aobjs;

		for (i = 0; i < setup->aobjs_num - 1; i++)
		{
			AObj *next_aobj = current_aobj + 1;
			current_aobj->next = next_aobj;
			current_aobj = next_aobj;
		}
		current_aobj->next = NULL;
	}
	else sGCAnimHead = NULL;

	if (setup->mobjs_num != 0)
	{
		MObj *current_mobj;
		sGCMaterialHead = current_mobj = setup->mobjs;

		for (i = 0; i < setup->mobjs_num - 1; i++)
		{
			MObj *mobj_next = current_mobj + 1;
			current_mobj->next = mobj_next;
			current_mobj = mobj_next;
		}
		current_mobj->next = NULL;
	}
	else sGCMaterialHead = NULL;

	if (setup->dobjs_num != 0)
	{
		DObj *current_dobj;
		sGCDrawHead = current_dobj = setup->dobjs;

		for (i = 0; i < setup->dobjs_num - 1; i++)
		{
			current_dobj->alloc_free = (DObj*) ((uintptr_t)current_dobj + setup->dobj_size);
			current_dobj = current_dobj->alloc_free;
		}
		current_dobj->alloc_free = NULL;
	}
	else sGCDrawHead = NULL;

	sGCDrawSize = setup->dobj_size;

	if (setup->sobjs_num != 0)
	{
		SObj *current_sobj;
		sGCSpriteHead = current_sobj = setup->sobjs;

		for (i = 0; i < setup->sobjs_num - 1; i++)
		{
			current_sobj->alloc_free = (SObj*) ((uintptr_t)current_sobj + setup->sobj_size);
			current_sobj = current_sobj->alloc_free;
		}
		current_sobj->alloc_free = NULL;
	}
	else sGCSpriteHead = NULL;

	sGCSpriteSize = setup->sobj_size;

	if (setup->cobjs_num != 0)
	{
		CObj *current_cobj;
		sGCCameraHead = current_cobj = setup->cameras;

		for (i = 0; i < setup->cobjs_num - 1; i++)
		{
			current_cobj->next = (CObj*) ((uintptr_t)current_cobj + setup->cobj_size);
			current_cobj = current_cobj->next;
		}
		current_cobj->next = NULL;
	}
	else sGCCameraHead = NULL;

	sGCCameraSize = setup->cobj_size;

	for (i = 0; i < (ARRAY_COUNT(sGCCommonLinks) + ARRAY_COUNT(gGCCommonLinks)) / 2; i++)
	{
		gGCCommonLinks[i] = sGCCommonLinks[i] = NULL;
	}
	for (i = 0; i < (ARRAY_COUNT(sGCCommonDLLinks) + ARRAY_COUNT(gGCCommonDLLinks)) / 2; i++)
	{
		gGCCommonDLLinks[i] = sGCCommonDLLinks[i] = NULL;
	}
	gcInitDLs();
	osCreateMesgQueue(&gGCMesgQueue, sGCMesgs, ARRAY_COUNT(sGCMesgs));

	sGCStacksActiveNum 	=
	sGCThreadsActive 	=
	sGCProcessesActive 	=
	sGCCommonsActiveNum =
	sGCMatrixesActiveNum=
	sGCAnimsActiveNum 	=
	sGCDrawsActiveNum 	=	
	sGCSpritesActiveNum =
	sGCCamerasActiveNum = 0;

	sGCProcessFunction = NULL;

	gcSetCameraMatrixMode(0);

	dGCCurrentStatus = nGCStatusSystem;
}
