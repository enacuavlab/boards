// Reuse the same sections as mobile tab panels and desktop tiles.
const mobile = matchMedia("(max-width: 959px)");
const nav = document.querySelector("nav");
const links = [...nav.querySelectorAll('a[href^="#"]')];
const panels = links.map((link) => document.querySelector(link.hash));
let active =
  panels.find((panel) => `#${panel.id}` === location.hash) ?? panels[0];

function renderLayout() {
  if (mobile.matches) nav.setAttribute("role", "tablist");
  else nav.removeAttribute("role");
  links.forEach((link, index) => {
    const panel = panels[index];
    const selected = panel === active;
    panel.hidden = mobile.matches && !selected;
    if (mobile.matches) {
      link.id = `tab-${panel.id}`;
      link.setAttribute("role", "tab");
      link.setAttribute("aria-controls", panel.id);
      link.setAttribute("aria-selected", String(selected));
      link.tabIndex = selected ? 0 : -1;
      panel.setAttribute("role", "tabpanel");
      panel.setAttribute("aria-labelledby", link.id);
      panel.tabIndex = 0;
    } else {
      for (const name of ["role", "aria-controls", "aria-selected", "tabindex"])
        link.removeAttribute(name);
      for (const name of ["role", "aria-labelledby", "tabindex"])
        panel.removeAttribute(name);
    }
  });
}
function activate(index) {
  active = panels[index];
  history.replaceState(null, "", links[index].hash);
  renderLayout();
  window.scrollTo(0, 0);
}
links.forEach((link, index) => {
  link.addEventListener("click", (event) => {
    if (!mobile.matches) return;
    event.preventDefault();
    activate(index);
  });
  link.addEventListener("keydown", (event) => {
    if (!mobile.matches) return;
    const target = {
      ArrowLeft: (index + links.length - 1) % links.length,
      ArrowRight: (index + 1) % links.length,
      Home: 0,
      End: links.length - 1,
    }[event.key];
    if (target === undefined) return;
    event.preventDefault();
    activate(target);
    links[target].focus();
  });
});
addEventListener("hashchange", () => {
  active =
    panels.find((panel) => `#${panel.id}` === location.hash) ?? panels[0];
  renderLayout();
});
mobile.addEventListener("change", renderLayout);
renderLayout();
