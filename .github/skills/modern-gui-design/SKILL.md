---
name: modern-gui-design
description: "Use when building or improving desktop app UIs in React, Python/Qt, or CSS. Produces functional yet modern, beautiful, and interactive interfaces with strong layout, typography, motion, and accessibility. Use especially for the ARROW desktop_app Qt UI."
argument-hint: "Describe the app, target platform, and the kind of UI you want improved"
user-invocable: true
---

# Modern GUI Design

Create polished, interactive user interfaces that feel intentional rather than generic. Use this skill when the user wants a desktop app, dashboard, control panel, form flow, data visualization view, or settings experience to look and feel substantially better.

## For This Workspace
- The primary target is the ARROW desktop app in `desktop_app/`.
- Keep the existing workflow intact: connect, monitor live data, arm/disarm, calibrate, and review results.
- Preserve safety-critical behavior and state gating in the UI; do not make fire/arm actions easier to trigger accidentally.
- Prefer PyQt6-native layout and styling improvements over large architectural changes unless the user asks for a redesign.
- Use the current panels as anchors: connection, live plot, arm/fire, calibration, and results.

## When to Use
- Modernize an existing desktop app UI
- Design a new UI in React, Python/Qt, CSS, or a mixed stack
- Improve visual hierarchy, spacing, readability, and interaction quality
- Make a technical app feel more premium, calm, and easy to use
- Add motion, feedback, state handling, and responsive behavior without clutter

## Core Outcome
Deliver interfaces that are:
- Functional first
- Visually distinctive, but not decorative for its own sake
- Comfortable to scan and operate quickly
- Accessible and responsive
- Ready to implement in the target stack

## Procedure
1. Inspect the current UI surface, workflows, and constraints.
2. Identify the primary user task and the most important state transitions.
3. Choose a clear visual direction before coding anything. For this repo, favor a crisp industrial control-room feel over generic app chrome.
4. Define layout hierarchy, information priority, and component structure.
5. Build the UI using the native stack unless a stronger reason exists to bridge stacks.
6. Add interaction feedback, meaningful motion, and clear empty/loading/error states.
7. Validate readability, spacing, keyboard access, and behavior on the target window sizes.
8. Refine until the interface feels cohesive, not assembled from defaults.

## Design Principles
- Use strong hierarchy: one obvious primary action per screen.
- Prefer purposeful typography over default stacks when possible.
- Use spacing, alignment, and grouping to communicate structure.
- Use a deliberate color system with semantic states.
- Avoid bland default panels and generic gray-on-white layouts.
- Add motion only when it clarifies change or reduces friction.
- Keep controls close to the data or action they affect.
- Make error, warning, and disconnected states impossible to miss.
- Preserve safety-critical flows and never hide destructive actions.
- In the ARROW desktop app, keep arm/fire/disarm affordances visually distinct and stateful.
- Make connection, continuity, armed state, and live telemetry easy to scan at a glance.
- Prefer a modern technical look with clear status chips, cards, and strong panel separation.
- Avoid decorative complexity that competes with thrust data or safety status.

## Stack Guidance
### React
- Build reusable components with clear props and state boundaries.
- Prefer CSS variables, design tokens, and component-level motion.
- Use responsive layout primitives and data-driven rendering.
- Keep charts, forms, and panels visually consistent.

### Python / Qt
- Use Qt layouts intentionally instead of ad hoc positioning.
- Style with Qt stylesheets where they improve clarity.
- Separate control panels, status regions, and data views cleanly.
- Use signals for cross-widget and cross-thread updates.
- Favor reusable panel styling helpers, consistent spacing, and readable status text.
- Treat the main window as a composed instrument panel: toolbar/header, primary plot, controls, and status surface.

### CSS / Web UI
- Define a theme with variables for spacing, radius, shadow, and color.
- Use depth, gradient, and contrast sparingly but deliberately.
- Ensure responsive behavior across common window sizes.
- Keep hover/focus/pressed states obvious and consistent.

## Validation Checklist
- The UI loads without layout overlap or clipping.
- The primary task is obvious within a few seconds.
- Important state changes are visible immediately.
- Keyboard navigation and focus states work.
- Empty, loading, connected, error, and disabled states are all handled.
- The design still works when the window is resized.
- The result looks deliberate, not like a default scaffold.
- For the ARROW desktop app, verify connect/disconnect state, armed/disarmed state, and continuity status remain obvious after styling changes.
- Verify the live plot, calibration view, and results view still stay readable at the default 1200x800 window size.

## Output Expectations
When using this skill, produce:
- A concise visual direction
- The implementation plan or code changes needed
- Clear notes on interactive states and responsive behavior
- Any accessibility or usability concerns that should be verified
