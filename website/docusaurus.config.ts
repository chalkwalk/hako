// SPDX-License-Identifier: MIT
import { themes as prismThemes } from 'prism-react-renderer';
import type { Config } from '@docusaurus/types';
import type * as Preset from '@docusaurus/preset-classic';

const config: Config = {
  title: 'Hako',
  tagline: 'A firmware platform for the Sonicware ELZ_1',
  favicon: 'img/favicon.png',

  future: {
    v4: true,
  },

  url: 'https://hako.chalkwalkmusic.com',
  baseUrl: '/',

  organizationName: 'chalkwalk',
  projectName: 'hako',

  onBrokenLinks: 'throw',

  i18n: {
    defaultLocale: 'en',
    locales: ['en'],
  },

  presets: [
    [
      'classic',
      {
        docs: {
          sidebarPath: './sidebars.ts',
          routeBasePath: 'docs',
          editUrl: 'https://github.com/chalkwalk/hako/tree/main/website/',
        },
        blog: false,
        theme: {
          customCss: './src/css/custom.css',
        },
      } satisfies Preset.Options,
    ],
  ],

  themeConfig: {
    image: 'img/social-card.png',
    colorMode: {
      defaultMode: 'dark',
      respectPrefersColorScheme: true,
    },
    navbar: {
      title: 'Hako',
      // Decorative: the title beside it carries the name.
      logo: { alt: '', src: 'img/logo.png' },
      items: [
        { type: 'docSidebar', sidebarId: 'docsSidebar', position: 'left', label: 'Guide' },
        { href: 'pathname:///apps/', label: 'Apps', position: 'left' },
        { href: 'https://github.com/chalkwalk/hako', label: 'GitHub', position: 'right' },
      ],
    },
    footer: {
      style: 'dark',
      links: [
        {
          title: 'For owners',
          items: [
            { label: 'Install', to: '/docs/install' },
            { label: 'Keep the stock synth', to: '/docs/keep-stock' },
            { label: 'Apps', href: 'pathname:///apps/' },
            { label: 'Going back', to: '/docs/going-back' },
          ],
        },
        {
          title: 'For developers',
          items: [
            { label: 'Tutorial', to: '/docs/tutorial' },
            { label: 'The SDK', to: '/docs/sdk' },
            { label: 'The hako command', to: '/docs/tools' },
          ],
        },
        {
          title: 'Project',
          items: [
            { label: 'GitHub', href: 'https://github.com/chalkwalk/hako' },
            { label: 'Contributing', href: 'https://github.com/chalkwalk/hako/blob/main/CONTRIBUTING.md' },
            { label: 'FAQ', to: '/docs/faq' },
          ],
        },
      ],
      copyright: `Hako is free software under the MIT licence. Copyright &copy; ${new Date().getFullYear()} ChalkWalk. Not by, affiliated with or supported by Sonicware; ELZ_1 is Sonicware's trademark.`,
    },
    prism: {
      theme: prismThemes.github,
      darkTheme: prismThemes.dracula,
      additionalLanguages: ['bash', 'c', 'python'],
    },
  } satisfies Preset.ThemeConfig,
};

export default config;
