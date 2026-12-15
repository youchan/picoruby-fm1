/*
 * Task.new(*args, name: nil) { |*args| ... } -> Task, for the mruby/c VM.
 *
 * mruby/c's Task has no Task.new: a task is a VM of its own, started from bytecode (Task.create).
 * This starts each task from one fixed piece of bytecode (tools/task_boot.rb, compiled by this
 * gem's mrbgem.rake), which takes the block and arguments Task.new left for that task
 * (Task.__take_job) and calls the block with them.
 *
 * The block runs in another VM than the one that made it, after the method that made it may have
 * returned. So it is detached first: it keeps its self, but not the frame it was made in. What that
 * means for the Ruby:
 *   - self in the block is what it was where the block was written (not main, as with the mruby
 *     VM's Task);
 *   - the block must not use the local variables around it (they lived in that frame): pass what it
 *     needs as Task.new's arguments, which the block gets as its parameters:
 *         Task.new(self, name: "player") { |player| player.run }
 */

#include <string.h>
#include <mrubyc.h>

extern const uint8_t picoruby_task_boot_irep[];

#if !defined(TASK_NEW_MAX_PENDING)
#define TASK_NEW_MAX_PENDING 8   /* tasks made but not started yet: they take their job within a tick */
#endif

static struct {
  mrbc_tcb *tcb;
  mrbc_value job;                /* [block, args] */
} pending[TASK_NEW_MAX_PENDING];

/* the block, detached from the frame it was made in (see above) */
static mrbc_value
detached_block(mrbc_vm *vm, mrbc_value *blk)
{
  mrbc_value p = mrbc_proc_new(vm, blk->proc->irep, 'B');
  if (p.proc == NULL) {
    return mrbc_nil_value();
  }
  mrbc_decref(&p.proc->self);
  p.proc->self = blk->proc->self;
  mrbc_incref(&p.proc->self);
  p.proc->callinfo = NULL;
  p.proc->callinfo_self = NULL;
  return p;
}

static void
c_task_new(mrbc_vm *vm, mrbc_value v[], int argc)
{
  /* mruby/c hands a C method its positional arguments as v[1..argc], then the keyword arguments
   * as one Hash (if any), then the block (nil if none) */
  mrbc_value *kw = mrbc_type(v[argc + 1]) == MRBC_TT_HASH ? &v[argc + 1] : NULL;
  mrbc_value *blk = &v[argc + (kw ? 2 : 1)];
  int npos = argc;
  if (mrbc_type(v[0]) != MRBC_TT_CLASS) {
    mrbc_raise(vm, MRBC_CLASS(NoMethodError), "Task.new is a class method");
    return;
  }
  if (mrbc_type(*blk) != MRBC_TT_PROC) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "Task.new needs a block");
    return;
  }

  const char *name = NULL;
  if (kw) {
    mrbc_value key = mrbc_symbol_value(mrbc_str_to_symid("name"));
    mrbc_value nv = mrbc_hash_get(kw, &key);
    if (mrbc_type(nv) == MRBC_TT_STRING) {
      name = mrbc_string_cstr(&nv);
    } else if (mrbc_type(nv) != MRBC_TT_NIL && mrbc_type(nv) != MRBC_TT_EMPTY) {
      mrbc_raise(vm, MRBC_CLASS(TypeError), "Task.new: name must be a String");
      return;
    }
  }

  int slot = -1;
  for (int i = 0; i < TASK_NEW_MAX_PENDING; i++) {
    if (pending[i].tcb == NULL) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    mrbc_raise(vm, MRBC_CLASS(RuntimeError), "Task.new: too many tasks not started yet");
    return;
  }

  mrbc_tcb *tcb = mrbc_tcb_new(MAX_REGS_SIZE, TASKSTATE_DORMANT, MRBC_TASK_DEFAULT_PRIORITY);
  if (tcb == NULL) {
    mrbc_raise(vm, MRBC_CLASS(NoMemoryError), "Task.new: no memory for the task");
    return;
  }
  tcb->vm.flag_permanence = 1;   /* as Task.create: a Task object refers to it after it ends */
  if (!mrbc_create_task(picoruby_task_boot_irep, tcb)) {
    mrbc_raise(vm, MRBC_CLASS(RuntimeError), "Task.new: the task did not load");
    return;
  }
  if (name) {
    mrbc_set_task_name(tcb, name);
  }

  mrbc_value args = mrbc_array_new(vm, npos);
  for (int i = 1; i <= npos; i++) {
    mrbc_incref(&v[i]);
    mrbc_array_push(&args, &v[i]);
  }
  mrbc_value job = mrbc_array_new(vm, 2);
  mrbc_value block = detached_block(vm, blk);
  mrbc_array_push(&job, &block);
  mrbc_array_push(&job, &args);
  pending[slot].tcb = tcb;
  pending[slot].job = job;

  mrbc_value ret = mrbc_instance_new(vm, v[0].cls, sizeof(mrbc_tcb *));
  *MRBC_INSTANCE_DATA_PTR(&ret, mrbc_tcb *) = tcb;
  mrbc_start_task(tcb);
  SET_RETURN(ret);
}

/* Task.__take_job -> [block, args] Task.new left for the task calling it, once; nil after */
static void
c_task_take_job(mrbc_vm *vm, mrbc_value v[], int argc)
{
  mrbc_tcb *me = mrbc_get_tcb(vm);
  for (int i = 0; i < TASK_NEW_MAX_PENDING; i++) {
    if (pending[i].tcb == me) {
      mrbc_value job = pending[i].job;   /* its reference passes to the return value */
      pending[i].tcb = NULL;
      pending[i].job = mrbc_nil_value();
      SET_RETURN(job);
      return;
    }
  }
  SET_NIL_RETURN();
}

void
mrbc_task_new_init(mrbc_vm *vm)
{
  mrbc_class *task = MRBC_CLASS(Task);
  mrbc_define_method(vm, task, "new", c_task_new);
  mrbc_define_method(vm, task, "__take_job", c_task_take_job);
}
