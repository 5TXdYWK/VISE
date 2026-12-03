# luau

First-party Luau plugin, built against the same C ABI as any other `.asi`. It will watch `scripts/`, run each file on a fiber (`on_tick`, `wait`), reload on save, and keep script errors from escaping into the host.

Not started. The API those scripts are written against is sketched in `scripts/examples/hello.lua`.
