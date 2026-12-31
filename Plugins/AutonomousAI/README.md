# Autonomous AI Framework

A C++ plugin for Unreal Engine 5.7 (checked against 5.7.4). Characters act on what they know, need, remember and feel, near a player as Actors and elsewhere as plain data. It does not use Behavior Trees and needs no engine changes, network service, neural network or language model.

## Validation status

Built and run on 2026-12-27 with the installed Unreal Engine 5.7.4 on an Apple Silicon Mac: Development Editor, headless (`-nullrhi`), in a separate host project. All 26 functional tests and the benchmark pass, there and inside UnrealRed. UnrealRed uses only memory, goal choice and planning, to pick where roaming Alt AI characters walk (`Source/UnrealRed/Private/RedFactionAutonomy.cpp`); a headless bot match confirmed that bots act on it.

**Validated by automated tests**

- GOAP, HTN, utility scoring, learning from failure, decision budget without starvation
- Beliefs, memory, rumours, no omniscience, cooperation, injury changing decisions
- Unattended settlement; an uprising that turns into a fight with both 5 s and 60 s steps
- Same result with parallel and serial thinking
- Save and load, background save, detection of damaged saves
- Actor acting at a place, noticing a missing path, damage reaching mind and speed
- Bodies appearing near a player, retiring and returning; Mass integration; StateTree task
- Walking on a real navigation mesh: round a wall, round an obstacle that appears on the way, and giving up on a sealed place for another one
- Smart Object slots: one agent per slot, a full place is left alone, slots freed when the user gets up or disappears
- Sight and hearing formulas, dialogue validation

**Compiles, but no test covers it**

- EQS context and test
- AI Perception events in a level, light estimation, Geometry Collection breaks
- World Partition streaming check, Gameplay Debugger, Inspector tab, asset factories
- Dialogue over HTTP with a real model
- Packaged builds and other platforms

**Experimental:** `UAutonNeuralPolicy` (no model, no test).

**Not supported:** Learning Agents, replication, direct Chaos Flesh or Niagara integration.

### Benchmark

One simulated second per step, at most 64 decisions per step, 600 steps, abstract agents only. Actors, animation and rendering are not included.

| Agents | Thinking | Median | p99 | Max |
| --- | --- | --- | --- | --- |
| 1,000 | parallel | 1.8 ms | 3.6 ms | 5.1 ms |
| 1,000 | serial | 2.3 ms | 9.3 ms | 11.2 ms |
| 10,000 | parallel | 3.7 ms | 7.4 ms | 10.4 ms |
| 10,000 | serial | 6.0 ms | 21.3 ms | 27.4 ms |

Saving 10,000 agents gives 4.1 MB. `Save` takes about 1.1 s; `SaveAsync` holds the calling thread for about 7 ms. Loading takes about 1.0 s and blocks, so do it behind a loading screen.

## Modules

| Module | Purpose |
| --- | --- |
| `AutonomousAICore` | Planning, minds, world simulation, saving. No Actors, no world, testable headless |
| `AutonomousAI` | World subsystem, Actor component, senses, Mass, StateTree, EQS, Smart Objects, dialogue, debugger |
| `AutonomousAIEditor` | Asset factories, validation, Autonomous AI Inspector tab |
| `AutonomousAITests` | Automation tests and benchmark |

Required plugins: StateTree, GameplayStateTree, SmartObjects. Mass Entity and NNE are engine modules in 5.7. The plugin is off by default; a project enables it in its `.uproject`.

## How a decision is made

1. **Learn.** The agent observes its surroundings. Each belief records its source (observed, communicated, inferred), confidence, age, informant and number of retellings. No belief means unknown, and planners treat unknown as neither true nor false.
2. **Project.** Needs, body, emotions, traits, schedule and beliefs become a flat list of facts.
3. **Score.** Utility considerations rank the goals. A new goal must win by a margin to interrupt the current one.
4. **Keep, repair or replan.** A plan that still works is kept. If only the current step became pointless, it is skipped. Otherwise the goal's HTN task is tried, then GOAP (A*).
5. **Act.** The world decides whether an action succeeds. Failure is remembered, makes that action dearer, and marks useless places.

Thinking runs on worker threads. Each agent writes only its own mind and reads the state others can see; changes to the world are then applied one by one in a fixed order.

## Extending it

- **Goals, actions, tasks:** create an *Auton Domain* asset (it starts with the built-in domain) and select it in Project Settings > Autonomous AI.
- **What an action does:** `FAutonWorld::RegisterAction`. Without a handler, the declared effects on the agent's own needs, goods and facts are applied.
- **Characters:** an *Auton Archetype* asset holds personality, schedule, belongings and pawn class.
- **Damage systems:** implement `IAutonBodyProvider` and call `RefreshBody`. Health, mobility, manipulation, vision, pain and bleeding feed planning, speed and emotion. `OnBodyChanged` supplies a gait for animation, and is the place to drive Niagara or Chaos Flesh.
- **Destruction:** add `UAutonDestructibleComponent` to an Actor with a Geometry Collection, or call `ReportDisturbance`.
- **StateTree:** the *Autonomous Plan Step* task and *Autonomous Action Is* condition.
- **EQS:** the *Believed Threats* context and *Remembered Place* test.
- **Dialogue models:** implement `IAutonDialogueProvider`. Replies pass a strict validator, and can only add a bounded, expiring preference for goals marked *Allow External Bias*. The supplied provider contacts loopback addresses only.

## Seeing what happens

- Gameplay Debugger, category *Autonomous*: goals, utility, plan, beliefs, relationships, LOD.
- Window > Tools > Debug > *Autonomous AI Inspector* during Play In Editor.
- Console: `Auton.Demo settlement|uprising|region <people>`, `Auton.Describe <id>`.
- Unreal Insights: `Auton_*` CPU scopes and `Auton/*` counters.

## Known limits

- An agent stops within its `AcceptanceRadius`, about 1 m from a Smart Object slot in the test. Aligning exactly with a bed or seat is left to animation.
- A full or unreachable place is avoided for about 15 minutes of simulated time, even if it becomes free sooner.
- The navigation tests use simple blocks, not Red Faction levels.
- After loading in a new session, call `RegisterArchetype` for each archetype, or its agents stay without bodies.
- `SaveSimulation` (Blueprint) blocks. `SaveAsync` is C++ only.
- Abstract agents walk in straight lines and ignore walls. Only Actors use the navigation mesh.
- Travel cost is measured from where the agent stands, not from the previous plan step.
- The result is repeatable for a seed and a sequence of steps. Embodied agents depend on physics and frame timing, and the optional millisecond budget depends on machine speed; neither is repeatable.
- Planning is parallel within a step and the step waits for it. It does not span frames.
- Mass holds a copy of each agent's needs and motion for integration and for other processors. Minds are ordinary arrays.
- Illumination is estimated from light components. It does not see Lumen bounce light or emissive surfaces.
- Fire, gas and similar hazards are not modelled; report them with `ReportDisturbance` or as body damage.
- The simulation runs on the authority only. Nothing is replicated.
- Conversations exchange beliefs. Spoken lines come from a small fixed set unless a model is connected.
- `UAutonNeuralPolicy` is experimental and has no test, because the project has no model for it. Learning Agents (Experimental in 5.7) was looked at and is not integrated.
- Chaos Flesh and Niagara have no direct integration, only the body and event interfaces.
