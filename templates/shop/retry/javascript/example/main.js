// A server answers at the third attempt, another one never, and a wrong password is not tried again.
import { retry } from '../retry.js';

const server = (worksAt) => {
  let calls = 0;
  return async () => {
    calls += 1;
    if (calls < worksAt) throw new Error(`no answer, call ${calls}`);
    return `answer to call ${calls}`;
  };
};
const wrongPassword = async () => { throw new TypeError('wrong password'); };

for (const [name, call] of [['slow', server(3)], ['dead', server(99)], ['strict', wrongPassword]]) {
  const waits = [];
  const options = { attempts: 4, final: (error) => error instanceof TypeError, sleep: async (s) => { waits.push(s); }, chance: () => 1 };
  const said = await retry(call, options).catch((error) => `error: ${error.message}`);
  console.log(name.padEnd(6), `${said}; waited ${JSON.stringify(waits)}`);
}
