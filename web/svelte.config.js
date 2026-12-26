// The hashes in the class names are kept short, because they are in the JavaScript too and cannot be compressed.
const names = new Map();

export default {
  compilerOptions: {
    runes: true,
    discloseVersion: false,
    cssHash: ({ hash, filename, css }) => {
      const file = filename ?? css;
      for (let length = 3; ; length++) {
        const name = 's' + hash(file).slice(-length);
        if ((names.get(name) ?? file) === file) { names.set(name, file); return name; }
      }
    },
  },
};
