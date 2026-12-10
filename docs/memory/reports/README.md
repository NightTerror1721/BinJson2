# Verification reports

`qa-parity` may write dated reports here. Keep them short and factual:

* task ID and environment (OS, SDK/compiler versions, CMake generator);
* exact commands and results;
* C# pass/fail/skipped counts;
* C++ test counts;
* findings in severity order with file/line and expected vs actual;
* final verdict.

Reports are evidence, not memory. The durable outcome belongs in `../status.md`,
`../porting-log.md` or the task handoff.

Delete a report once its findings are resolved and recorded, or keep it if the evidence is
still useful for a regression. Do not commit large logs.
