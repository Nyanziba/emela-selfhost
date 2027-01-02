import assert from 'node:assert/strict';
import { pathToFileURL } from 'node:url';

const m = await import(pathToFileURL(process.argv[2]));
function show(callback) {
  const failure = callback(7);
  const key = Symbol.for('emela.fail');
  assert.equal(failure[key](), 'Lost(id: 7)');
  failure.notes = ['first', 'second'];
  return failure[key]();
}
for (const text of [show(m.make()), show(m.factory()()), m.pass(show)]) {
  assert.equal(text, 'Lost(id: 7)\nfirst\nsecond');
}
console.log('ok returned callbacks');
