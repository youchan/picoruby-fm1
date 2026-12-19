# Task.new(*args, name: nil) { |*args| ... } for the mruby/c VM, whose built-in Task has only
# Task.create(bytecode) (picoruby-task-ext, the older way to get it, is deprecated). PicoRuby's
# picoruby-psg (PSG::Synth) and picoruby-midibase-mml (MML::Player) start their loops so.
MRuby::Gem::Specification.new('picoruby-task-new') do |spec|
  spec.license = 'MIT'
  spec.author  = 'youchan'
  spec.summary = 'Task.new with a block, for the mruby/c VM'
  spec.require_name = 'task-new'

  # Every task starts by running tools/task_boot.rb: compiled here with this build's mrbc into a C
  # array (picoruby_task_boot_irep), so its bytecode always matches the VM's.
  boot_rb = "#{dir}/tools/task_boot.rb"
  boot_c = "#{build_dir}/task_boot.c"
  file boot_c => [boot_rb, build.mrbcfile, __FILE__] do |t|
    mkdir_p File.dirname(t.name)
    File.open(t.name, 'w') do |f|
      mrbc.run(f, boot_rb, 'picoruby_task_boot_irep', cdump: false)
    end
  end
  spec.objs << objfile(boot_c.pathmap("%X"))
  file objfile(boot_c.pathmap("%X")) => boot_c
end
