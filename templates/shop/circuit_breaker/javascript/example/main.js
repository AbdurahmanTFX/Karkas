// A service is down from the third second to the ninth. One call a second, and nobody waits for it in vain.
import { CircuitBreaker } from '../circuit_breaker.js';

let now = 0;
const breaker = new CircuitBreaker(2, 3, () => now);
for (; now < 12; now += 1) {
  const at = `${String(now).padStart(2)} s `;
  if (!breaker.allow()) {
    console.log(at, 'not called');
  } else if (now >= 3 && now < 9) {
    breaker.failure();
    console.log(at, 'called, it failed');
  } else {
    breaker.success();
    console.log(at, 'called, it works');
  }
}
