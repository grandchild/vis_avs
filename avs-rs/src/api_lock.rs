use std::cell::Cell;
use std::sync::{Mutex, MutexGuard};

static API_LOCK: Mutex<()> = Mutex::new(());
thread_local! {
    static IN_API: Cell<bool> = const { Cell::new(false) };
}

pub(crate) struct ApiGuard {
    lock: Option<MutexGuard<'static, ()>>,
}

impl ApiGuard {
    pub(crate) fn enter() -> Self {
        if IN_API.with(Cell::get) {
            return Self { lock: None };
        }
        let lock = match API_LOCK.lock() {
            Ok(lock) => lock,
            Err(poisoned) => poisoned.into_inner(),
        };
        IN_API.with(|inside| inside.set(true));
        Self { lock: Some(lock) }
    }
}

impl Drop for ApiGuard {
    fn drop(&mut self) {
        if self.lock.is_some() {
            IN_API.with(|inside| inside.set(false));
        }
    }
}
