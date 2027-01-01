// The download links point straight at the setup file, so they work without this script.
// It only opens the install steps while the browser downloads.
const dialog = document.getElementById("install-dialog");

for (const link of document.querySelectorAll("[data-download]"))
  link.addEventListener("click", () => dialog.showModal());

dialog.querySelector(".close").addEventListener("click", () => dialog.close());
dialog.addEventListener("click", (event) => {
  if (event.target !== dialog) return; // a click on the backdrop lands on the dialog itself
  const box = dialog.getBoundingClientRect();
  const inside = event.clientX >= box.left && event.clientX <= box.right && event.clientY >= box.top && event.clientY <= box.bottom;
  if (!inside) dialog.close();
});
