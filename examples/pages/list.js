// Scrollable list built from data: createElement for the first build, innerHTML for rebuilds.
const list = document.getElementById('list');
const status = document.getElementById('status');
let generation = 0;
let selected = null;

const files = (gen) => {
  const out = [];
  for (let i = 0; i < 200; i++) {
    out.push({ name: (gen ? 'run-' : 'file-') + String(i + 1).padStart(3, '0') + (gen ? '.log' : '.txt'), size: ((i * 37) % 900 + 12) + ' KB' });
  }
  return out;
};

const select = (row, f) => {
  if (selected) selected.classList.remove('sel');
  selected = row;
  row.classList.add('sel');
  status.textContent = 'Selected ' + f.name + ' (' + f.size + ')';
};

const buildWithCreateElement = (data) => {
  data.forEach((f, i) => {
    const row = document.createElement('div');
    row.className = 'row';
    const idx = document.createElement('div');
    idx.className = 'idx';
    idx.textContent = String(i + 1);
    const name = document.createElement('div');
    name.className = 'name';
    name.textContent = f.name;
    const size = document.createElement('div');
    size.className = 'size';
    size.textContent = f.size;
    row.appendChild(idx);
    row.appendChild(name);
    row.appendChild(size);
    row.addEventListener('click', () => select(row, f));
    list.appendChild(row);
  });
};

const buildWithInnerHTML = (data) => {
  list.innerHTML = '';
  list.innerHTML = data.map((f, i) => '<div class="row"><div class="idx">' + (i + 1) + '</div><div class="name">' + f.name + '</div><div class="size">' + f.size + '</div></div>').join('');
  const rows = list.children;
  for (let i = 0; i < rows.length; i++) rows[i].addEventListener('click', () => select(rows[i], data[i]));
};

buildWithCreateElement(files(0));
document.getElementById('rebuild').addEventListener('click', () => {
  generation++;
  selected = null;
  buildWithInnerHTML(files(generation % 2));
  list.scrollTop = 0;
  status.textContent = 'Rebuilt (' + list.children.length + ' rows, generation ' + generation + ')';
});
