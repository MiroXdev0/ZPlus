const button = document.querySelector(".menu");
button?.addEventListener("click", () => {
  const nav = document.querySelector("header nav");
  const open = button.getAttribute("aria-expanded") !== "true";
  button.setAttribute("aria-expanded", String(open));
  nav?.classList.toggle("open", open);
});
for (const block of document.querySelectorAll("pre")) {
  const copy = document.createElement("button");
  copy.className = "copy";
  copy.type = "button";
  copy.textContent = "Copy";
  copy.setAttribute("aria-label", "Copy code example");
  copy.addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText(block.querySelector("code")?.innerText ?? block.innerText);
      copy.textContent = "Copied";
      window.setTimeout(() => { copy.textContent = "Copy"; }, 1400);
    } catch { copy.textContent = "Select and copy"; }
  });
  block.append(copy);
}
