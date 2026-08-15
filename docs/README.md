# GASB ONE Documentation Index

Several documents deliberately cover the same subjects from different angles. This index states
**which file wins** for each subject and **which files must never be hand-edited**, so overlapping
content stops being ambiguous.

## Document classes

| Class | Meaning | Editing rule |
|---|---|---|
| **SOURCE** | Supplied by the owner. Requirements input. | **Never edit.** Corrections go in `GASB_ONE_Stepwise_Codegen_Plan.md` §5 or `ARCHITECTURE.md` §3. |
| **DERIVED** | Machine-generated from a SOURCE file. | **Never hand-edit.** Regenerate from the source. |
| **WORKING** | Maintained by hand as the project advances. | Edit freely; keep consistent with SOURCE. |
| **RECORD** | Append-only history of what happened. | Append only; never rewrite past entries. |

## The files

| File | Class | Authoritative for |
|---|---|---|
| `GASB_ONE_Stepwise_Codegen_Plan.md` *(repo root)* | SOURCE | **Phase order, corrections, protocol standards.** The master prompt; deliberately at the root because it references `docs/` as its inputs. |
| `docs/GASB_ONE_RP2350_madflight_Build_Guide_Rev3.docx` | SOURCE | **Hardware truth:** wiring, power, pinout, mixing maths, bench stages, safety. Its Arduino/madflight firmware sections are reference only. |
| `docs/TOOLCHAIN.txt` | SOURCE | **Engineering rules:** architecture constraints, FreeRTOS rules, safety coding rules, testing strategy, risk register. Its *phase numbering* is superseded — see the crosswalk in `PHASE_PLAN.md`. |
| `docs/generated/GASB_ONE_Build_Guide_Rev3.md` | DERIVED | Nothing. It is a Pandoc extraction of the DOCX above, kept only so the guide is greppable and diffable. Same content, different format — **not a second opinion.** |
| `docs/generated/images/` | DERIVED | Nothing. Figures extracted from the same DOCX. |
| `docs/ARCHITECTURE.md` | WORKING | **Design decisions**, resolved source conflicts, task table, IPC inventory, diagrams, safety invariants. Approved at Phase 0. |
| `docs/PHASE_PLAN.md` | WORKING | **Every phase's steps, automated tests, and owner checkboxes, defined ahead of time.** Also holds the only phase-numbering crosswalk. |
| `docs/BRING_UP.md` | WORKING | The **expanded bench runbook for the phase being executed now**: allowed hardware, exact commands, expected console output. Expanded from `PHASE_PLAN.md` when a phase starts. |
| `docs/BRING_UP_LOG.md` | RECORD | **What actually happened**: dated results, commits, measurements, anomalies, approvals. |
| `docs/BUILDING.md` | WORKING | Toolchain setup, presets, outputs, **host ports and probe identity**, flash and debug commands. |
| `docs/TESTING.md` | WORKING | How tests are run and the evidence policy. *What* is tested per phase lives in `PHASE_PLAN.md`. |
| `docs/PARAMETERS.md` | WORKING | The parameter catalogue: IDs, types, defaults, ranges, policies. |
| `docs/DEPENDENCIES.md` | WORKING | Pinned submodule commits, licenses, purpose, modifications. |
| `docs/REQUIREMENTS_TRACEABILITY.md` | WORKING | Requirement → authority → phase → evidence mapping. |
| `docs/RISK_REGISTER.md` | WORKING | Risks, likelihood, impact, controls, owners. |
| `docs/SAFETY.md` | WORKING | The standing safety rules, in one short list. |
| `docs/HARDWARE_AS_BUILT.md` | WORKING | **What the firmware actually does with the hardware**, plus the Rev3 deviation register. Supersedes Rev3 §5/§6/§8 for the live implementation; Rev3 remains authoritative for §3, §4, §7, §9, §10, §12. |
| `docs/hardware/PINOUT_NETS.md` | WORKING | **Canonical KiCad net names** for every GPIO and rail, with physical pin numbers and ADC channel allocation. |
| `docs/hardware/KICAD_HIERARCHY.md` | WORKING | Hierarchical sheet structure, per-sheet content, hierarchical pin inventory, global-vs-local scoping rules. |
| `docs/hardware/PCBA_MIGRATION.md` | WORKING | Dev-board → single-board roadmap, the mandatory connector standard, on-board vs off-board partitioning, layout rules. |
| `docs/hardware/HW_EXPANSION.md` | WORKING | Current sensing, per-cell voltage monitoring, external magnetometer — circuits, values and error budgets. |
| `docs/RTOS_CXX_ORIENTATION.md` | WORKING | Beginner-oriented explanation of the current C++ task model, scheduling vocabulary, and ownership rules. |
| `docs/HTTP_API.md` | *(Phase 3)* | Endpoints, auth, schemas, error codes. |
| `docs/LOG_FORMAT.md` | *(Phase 15)* | Binary black-box record format. |

## Overlaps and who wins

These subjects genuinely appear in more than one file. That is intentional; the ranking is not.

| Subject | Winner | Also appears in (informational only) |
|---|---|---|
| GPIO / pin assignments | `include/board/BoardDefinition.hpp` — it is compile-time enforced | Master §3.1, Guide §5, `ARCHITECTURE.md` §9.2, `HARDWARE_AS_BUILT.md` §3 |
| Net names for schematic capture | `docs/hardware/PINOUT_NETS.md` | Nowhere else — pin *numbers* come from `BoardDefinition.hpp`, net *names* come from here |
| Live peripheral configuration (baud, framing, ADC channel, bus instance) | `docs/HARDWARE_AS_BUILT.md` §3 | Guide §8.2 is madflight configuration and is **inert** — see `ARCHITECTURE.md` §3 |
| Connector selection | `docs/hardware/PCBA_MIGRATION.md` §3 | Guide §6 describes point-to-point wiring for the dev-board stage |
| Phase order and numbering | `PHASE_PLAN.md` crosswalk | Master §8, `TOOLCHAIN.txt` phases, Guide stages, `ARCHITECTURE.md` §9.13 |
| Per-phase acceptance checkboxes | `PHASE_PLAN.md` | `BRING_UP.md` (expanded copy for the active phase only) |
| Channel map | Master §4.2 (AETR correction) | Guide §8.3 and `TOOLCHAIN.txt` are **wrong** here — both put throttle on ch4; see `ARCHITECTURE.md` §3 |
| Bring-up stage procedures | Guide §10 stages 0–8 | Restated per phase in `PHASE_PLAN.md` |
| Serial ports, probe, OpenOCD | `BUILDING.md` §"Host ports and probe identity" | Master §3.4 (rationale for why no UART is consumed) |
| Parameter defaults | `PARAMETERS.md` | Master §1, `TOOLCHAIN.txt` |
| Safety rules | `SAFETY.md` | Master §2, Guide §10, `ARCHITECTURE.md` §4 |

## Known intentional duplication

- **The build guide exists twice** (`.docx` and `generated/*.md`). Required by the source-preservation
  policy in `TOOLCHAIN.txt`: the original is preserved untouched, and a readable extraction is
  committed alongside it. The Markdown copy carries its source SHA-256 in its header. If the DOCX is
  ever replaced, regenerate the Markdown rather than editing it.
- **`TOOLCHAIN.txt` numbers phases differently from the master plan.** It is a SOURCE file and is not
  edited to match. Use the crosswalk in `PHASE_PLAN.md`.
