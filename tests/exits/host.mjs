export function get() { return globalThis.host.get(); }
export function save(a) { globalThis.host.saved = a; }
export function callback(f) { return f(globalThis.host.get()); }
export function late() { setTimeout(() => { throw new TypeError('late') }, 0); }
