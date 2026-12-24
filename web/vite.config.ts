import { defineConfig } from 'vite'

// The web and desktop builds ship the same font, icons and starter notes.
export default defineConfig({
  publicDir: '../desktop/resources',
  server: { host: '127.0.0.1', proxy: { '/api': 'http://127.0.0.1:8080' } },
  build: { target: 'es2022', rolldownOptions: { input: ['index.html', 'terminal.html'] } },
})
