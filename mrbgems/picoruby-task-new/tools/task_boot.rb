# The first code of every task Task.new starts (src/task_new.c): it takes the block and arguments
# Task.new left for this task and runs them. mrbgem.rake compiles it into picoruby_task_boot_irep.
job = Task.__take_job
job[0].call(*job[1]) if job
