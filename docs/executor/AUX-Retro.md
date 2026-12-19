# A/UX retrospective • From the first dialog to grep

19 December 2026 • Executor Qt and browser WASM • wash/aux311

The first convincing result was seeing Apple's own code change the command
from ls to ls -a after a checkbox click. The stronger test was running
[grep](AUX-Hybrid.md#h3--grep). It exposed what we had learned about one
dialog and what we could already reuse for another.

## What changed our approach

Early on, following one fault at a time was productive. It established
which failures Apple expected, which memory belonged to the UNIX CPU
and where Commando moved its QuickDraw globals. Each of those discoveries
changed several later decisions. Once we had a complete Q800 run through
exit, stopping at every trap was costing us a rebuild for information
already in the trace.

Mick suggested implementing whole API families up front. Dialogs and
controls made a good first test because creating, finding, changing and
disposing a control all depend on the same handle identity. We generated
the Pascal stack handling from Executor's existing Multiversal definitions.
Explicit adapters own the objects that cross address spaces. The first
batch moved the Qt replay from NewDialog to ShowWindow, with 436 calls
in matching order after accounting for environment lookups.

The next two results qualify that success.

* The generated PtInRect adapter compiled and dispatched correctly but
  misread an inside point. Executor's Point has native fields while Rect
  already contains guest fields. A tiny synthetic COFF program caught the
  byte-order error. Keep a value test beside each new conversion rule.
* All 97 Toolbox words in the original reference had routes while the
  title still overlapped the options and the preview was blank. Following
  guest calls inside UpdateDialog exposed the missing work. The guest
  control definition and two user items now draw on the COFF CPU, with
  nested Toolbox calls and a checked return to the interrupted program.
  Keep a screenshot and an assertion on drawn text beside the call counts.

## What grep settled

The new definition opened a 30-item dialog using the same path. It needed
clipping, label drawing and editable TextEdit handles. Apple reads the
length through GetHandleSize and then reads the text bytes. A correct
host-side field alone could still leave an incorrect guest command.

The browser test edits a pattern with Backspace, checks the preview,
runs the original shell and grep, verifies the output and status, and
checks Finder is front again. A no-match case proves that status 1 with
no matching lines survives the whole path. The bridge contains no grep
parser. Tests and fixtures select the command.

The [combined census](AUX-Coverage.md) now has 153 routed entries out
of 156 observed across two commands. The much broader inventory has
205 routes out of 1,305 candidates. Each new interaction can expand the
first denominator. We should use it to predict the next batch and use
behavior to decide when that batch works.

## Where to spend the next day

Clicking Files to search reached the Standard File package at ADEA.
Start with one file in the Q800 guest, trace selection and cancellation,
and compare the resulting argv with the UNIX path. The important question
is how a Mac selection identifies exactly the file the shell will read.
Settle that before committing to a persistent filesystem or a general
file picker. Keep the stdin tests as a control.

The three unhandled calls shared by both runs are worth tracking.
Neither successful run depended on them. Prioritize them when tests
show an observable difference. CommandShell at A08B and the intermittent
Finder fault at 00004d76 remain separate investigations.
