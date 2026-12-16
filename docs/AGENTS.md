# Documentation

Start with [the index](README.md) and its [update rules](README.md#keeping-the-documentation-current).
Keep each fact in one place and link to it.

- `PLAN.md` sets the work order and links to the task rows in `plan/`.
  Keep one status row per task. Update its result, evidence and remaining
  steps there. Change the summary when a priority or blocker changes.
- `structure/` maps source files and automated tests. `STRUCTURE.md`
  covers boot, address space, the build and CI.
- `testing/` holds manual checks by subsystem. `TESTING.md` indexes them
  and lists exit codes. Preserve old anchors when moving content.
- Use the [specification index](cleanroom/README.md) for clean-room work.
  Check relative links and fragments from the file that contains them.
