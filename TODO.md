# MIPS_QT6 TODO

Open items for the MIPS host application. Completed items move to `Revision.md` with the release they ship in.

## Bugs

- [ ] **Closing a control panel can hang the app while a panel script is running** (found 2026-12-20, QUAD.cfg
  with the QUADcount Detector setup child panel, no MIPS connected: open the child, close it, then closing the
  QUAD panel hung).
  - Cause (from the code, not yet confirmed in a debugger): every `mips.` call a script makes uses a
    `Qt::BlockingQueuedConnection` to the GUI thread (`JSengine` constructor, `scriptingconsole.cpp`).
    `ControlPanel::~ControlPanel()` runs on the GUI thread and deletes the scripts; `Script::~Script()` calls
    `engine->setInterrupted(true)`, then `thread->quit()` and `thread->wait()`. If the script thread is inside a
    `mips.` call at that moment, it waits for the GUI thread and the GUI thread waits for it: deadlock.
    `setInterrupted` only takes effect at the next JavaScript statement, so it cannot break a call already
    waiting. `ScriptButton` has the same pattern.
  - Most likely with a script that never ends (an endless `while(true)` in StartUp, as the old QUAD.cfg had),
    but any long script (Cal mode, a scan, a sweep) can be caught by a panel close. Deleting a child panel
    (`Cpanels[i]->cp`) first makes the close longer, which may be why the child panel made it show up.
  - Workaround in place: QUAD.cfg (Products/MIPS/RFquad/ControlPanels) no longer loops in StartUp; a hidden CallOnUpdate
    Monitor script does that work in short runs.
  - Proposed fix: first thing in `ControlPanel::~ControlPanel()`, before `Command("On exit")` and before
    anything is deleted, interrupt every script and keep servicing their calls until all have stopped, with a
    time limit. Nothing is deleted yet, so the calls still land on a live panel:

    ```cpp
    foreach(Script *s, scriptObj)          s->interrupt();
    foreach(ScriptButton *b, ScripButtons) b->interrupt();
    QElapsedTimer t; t.start();
    auto anyRunning = [&]{
        foreach(Script *s, scriptObj)          if(s->isRunning()) return true;
        foreach(ScriptButton *b, ScripButtons) if(b->isRunning()) return true;
        return false; };
    while(anyRunning() && t.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    ```

    `engine` is private in `Script` and `ScriptButton`, so add public `interrupt()` (calls
    `engine->setInterrupted(true)`) and `isRunning()` (returns `engine->isRunning`) to both. Child panels get
    the same treatment through their own destructor (`delete Cpanels[i]->cp`).
  - Test: a cfg whose StartUp loops on `mips.Command(...)` with no `msDelay`; open a child panel, close it,
    close the parent, with and without a MIPS connected. Also close during a scan, and during Cal mode in
    QUAD.cfg.

## Control panel

- [ ] **Make Ccontrol ComboBoxes wider** (requested 2026-12-20). The combo box is a fixed 70 px wide
  (`ccontrol.cpp`, `Ctype == "ComboBox"`: `comboBox->setGeometry(70, 0, 70, 21)`, units label at 150,
  frame 241 px), which cuts off longer entries. Options: a wider default (e.g. 100 to 120 px, moving the
  units label and growing the frame to match), and/or an optional width from the cfg, like the `StringL`
  type that widens LineEdits. Check existing panels (Multi-MIPS.cfg, QUAD.cfg, MIPS_Demo.cfg) for controls
  placed right of a ComboBox that a wider default would overlap.
