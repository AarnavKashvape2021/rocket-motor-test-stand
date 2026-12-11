# One module per screen. Each page has refresh(view: StandView) and emits command(name,
# args) for the LinkWorker and navigate(page) for the sidebar; pages never talk to the
# link directly.
