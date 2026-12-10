'use strict';

const E200Language = (() => {
  const key = 'e200-web-language';
  const picker = document.getElementById('ui-language');
  const nodes = Array.from(document.querySelectorAll('[data-zh], [data-zh-label], [data-zh-placeholder]'), node => ({
    node, text: node.textContent, label: node.getAttribute('aria-label'), placeholder: node.getAttribute('placeholder'),
  }));
  let language = 'en';
  try { if (localStorage.getItem(key) === 'zh-CN') language = 'zh-CN'; } catch { /* Storage is optional. */ }

  const text = (english, chinese) => language === 'zh-CN' ? chinese : english;
  function render() {
    document.documentElement.lang = language;
    picker.value = language;
    for (const entry of nodes) {
      const {node} = entry;
      if (node.hasAttribute('data-zh')) node.textContent = text(entry.text, node.dataset.zh);
      if (node.hasAttribute('data-zh-label')) node.setAttribute('aria-label', text(entry.label, node.dataset.zhLabel));
      if (node.hasAttribute('data-zh-placeholder'))
        node.setAttribute('placeholder', text(entry.placeholder, node.dataset.zhPlaceholder));
    }
  }
  const listeners = [];
  picker.onchange = () => {
    language = picker.value === 'zh-CN' ? 'zh-CN' : 'en';
    try { localStorage.setItem(key, language); } catch { /* Apply even without storage. */ }
    render();
    for (const listener of listeners) listener();
  };
  render();
  return {text, onChange: listener => listeners.push(listener)};
})();
