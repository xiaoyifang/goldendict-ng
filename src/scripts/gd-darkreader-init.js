// Bootstrap for the Dark Reader library (darkreader.js), loaded right after
// it by article_maker.cc when dark reader mode is enabled.
(() => {
  if (window.gdDarkModeInjected) return;
  window.gdDarkModeInjected = true;

  function gdFetchShim(src) {
    if (src.startsWith("gdlookup://")) {
      // See https://github.com/goldendict/goldendict/issues/363
      console.error("Dark Reader discovered unexpected URL", src);
      return Promise.resolve({ blob: () => new Blob() });
    }
    if (
      src.startsWith("qrcx://") ||
      src.startsWith("qrc://") ||
      src.startsWith("bres://") ||
      src.startsWith("gico://")
    ) {
      // This is a resource URL, need to fetch and transform
      return new Promise((resolve) => {
        const img = document.createElement("img");
        img.src = src;
        img
          .decode()
          .then(() => {
            const canvas = document.createElement("canvas");
            canvas.width = img.naturalWidth;
            canvas.height = img.naturalHeight;
            const ctx = canvas.getContext("2d");
            ctx.drawImage(img, 0, 0);
            canvas.toBlob((blob) => {
              resolve({ blob: () => blob });
            });
          })
          .catch(() => {
            // Broken or undecodable image, hand out an empty blob instead of hanging
            resolve({ blob: () => new Blob() });
          });
      });
    }
    // This is a standard URL, can fetch it directly
    return fetch(src);
  }
  DarkReader.setFetchMethod(gdFetchShim);
  // mode: 1 = Filter mode. brightness/contrast/sepia/grayscale are
  // filter-mode parameters; DarkReader's default dynamic mode ignores
  // them entirely, so user-configured values would have no effect.
  const settings = {
    mode: 1,
    ...(window.gdDarkReaderSettings || {
      brightness: 100,
      contrast: 90,
      sepia: 10,
    }),
  };
  DarkReader.enable(settings);
})();
