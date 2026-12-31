// As much of a page as a table needs, for tests without a browser: elements, their attributes, focus and events that go down and up again.
class Node {
  constructor(document, type, name) {
    Object.assign(this, { ownerDocument: document, nodeType: type, nodeName: name, parentNode: null, childNodes: [], listeners: [] });
  }

  get firstChild() { return this.childNodes[0] ?? null; }

  get lastChild() { return this.childNodes.at(-1) ?? null; }

  get nextSibling() { return this.parentNode?.childNodes[this.parentNode.childNodes.indexOf(this) + 1] ?? null; }

  get parentElement() { return this.parentNode?.nodeType === 1 ? this.parentNode : null; }

  get textContent() { return this.nodeType === 3 ? this.nodeValue : this.childNodes.map((child) => child.textContent).join(''); }

  set textContent(text) {
    if (this.nodeType === 3) this.nodeValue = String(text);
    else this.replaceChildren(...(text === '' ? [] : [text]));
  }

  get data() { return this.nodeValue; }

  set data(text) { this.nodeValue = text; }

  insertBefore(child, before) {
    child.remove();
    const at = before ? this.childNodes.indexOf(before) : this.childNodes.length;
    this.childNodes.splice(at, 0, child);
    child.parentNode = this;
    return child;
  }

  appendChild(child) { return this.insertBefore(child, null); }

  append(...children) { children.forEach((child) => this.appendChild(child instanceof Node ? child : this.ownerDocument.createTextNode(child))); }

  removeChild(child) {
    child.remove();
    return child;
  }

  replaceChildren(...children) {
    [...this.childNodes].forEach((child) => child.remove());
    this.append(...children);
  }

  remove() {
    if (!this.parentNode) return;
    if (this.contains(this.ownerDocument.activeElement)) this.ownerDocument.activeElement = this.ownerDocument.body;
    this.parentNode.childNodes.splice(this.parentNode.childNodes.indexOf(this), 1);
    this.parentNode = null;
  }

  contains(other) {
    for (let node = other; node; node = node.parentNode) if (node === this) return true;
    return false;
  }

  addEventListener(type, act, options) { this.listeners.push({ type, act, capture: options === true || Boolean(options?.capture) }); }

  removeEventListener(type, act) { this.listeners = this.listeners.filter((one) => one.type !== type || one.act !== act); }

  dispatchEvent(event) {
    const way = [];
    for (let node = this; node; node = node.parentNode) way.push(node);
    event.target = this;
    const tell = (node, capture) => {
      event.currentTarget = node;
      node.listeners.filter((one) => one.type === event.type && one.capture === capture).forEach((one) => !event.stopped && one.act.call(node, event));
    };
    [...way].reverse().forEach((node) => tell(node, true));
    way.forEach((node) => tell(node, false));
    return !event.defaultPrevented;
  }
}

class Element extends Node {
  constructor(document, name) {
    super(document, 1, name.toUpperCase());
    Object.assign(this, { tagName: this.nodeName, localName: name, namespaceURI: 'http://www.w3.org/1999/xhtml', attributes: new Map(), style: {} });
  }

  setAttribute(name, value) { this.attributes.set(name.toLowerCase(), String(value)); }

  getAttribute(name) { return this.attributes.get(name.toLowerCase()) ?? null; }

  removeAttribute(name) { this.attributes.delete(name.toLowerCase()); }

  hasAttribute(name) { return this.attributes.has(name.toLowerCase()); }

  get disabled() { return this.hasAttribute('disabled'); }

  // "tbody tr", "th button", "[role=status]"
  querySelectorAll(selector) {
    const parts = selector.split(' ');
    const fits = (element, part) => {
      const [, name, attribute, value] = /^(\w*)(?:\[([\w-]+)=?([^\]]*)\])?$/.exec(part);
      return (!name || element.localName === name) && (!attribute || (element.hasAttribute(attribute) && (!value || element.getAttribute(attribute) === value)));
    };
    const found = [];
    const look = (element, left) => {
      for (const child of element.childNodes.filter((node) => node.nodeType === 1)) {
        const here = fits(child, left[0]);
        if (here && left.length === 1) found.push(child);
        look(child, here && left.length > 1 ? left.slice(1) : left);
      }
    };
    look(this, parts);
    return found;
  }

  querySelector(selector) { return this.querySelectorAll(selector)[0] ?? null; }

  focus() { this.ownerDocument.activeElement = this; }
}

function smallDocument() {
  const document = new Node(null, 9, '#document');
  const window = { document, event: undefined, HTMLIFrameElement: class {}, getSelection: () => null, addEventListener() {}, removeEventListener() {} };
  Object.assign(document, {
    defaultView: window,
    createElement: (name) => new Element(document, name),
    createTextNode: (text) => Object.assign(new Node(document, 3, '#text'), { nodeValue: String(text) }),
  });
  document.documentElement = document.appendChild(document.createElement('html'));
  document.body = document.documentElement.appendChild(document.createElement('body'));
  document.activeElement = document.body;
  return document;
}

const settled = () => new Promise((resume) => { setImmediate(resume); });

async function send(element, type, more) {
  const event = {
    type, bubbles: true, cancelable: true, timeStamp: performance.now(), defaultPrevented: false, ...more,
    preventDefault() { this.defaultPrevented = true; },
    stopPropagation() { this.stopped = true; },
  };
  element.dispatchEvent(event);
  await settled();
  return event;
}
// What a person does. A disabled button is not pressed.
const click = (element) => (element.disabled ? settled() : send(element, 'click', { button: 0, detail: 1 }));
const press = (element, key) => send(element, 'keydown', { key });

const page = smallDocument();
Object.assign(globalThis, { window: page.defaultView, document: page, click, press }); // exports nothing: it is loaded as a module and as a script
