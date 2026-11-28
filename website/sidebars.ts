// SPDX-License-Identifier: MIT
import type { SidebarsConfig } from '@docusaurus/plugin-content-docs';

const sidebars: SidebarsConfig = {
  docsSidebar: [
    'intro',
    { type: 'category', label: 'Owners', collapsed: false, items: ['install', 'going-back'] },
    { type: 'category', label: 'Developers', collapsed: false, items: ['tutorial', 'sdk', 'tools', 'hardware'] },
    'faq',
  ],
};

export default sidebars;
