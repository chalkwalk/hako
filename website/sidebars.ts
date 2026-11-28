// SPDX-License-Identifier: MIT
import type { SidebarsConfig } from '@docusaurus/plugin-content-docs';

const sidebars: SidebarsConfig = {
  docsSidebar: [
    'intro',
    {
      type: 'category', label: 'For owners', collapsed: false,
      link: { type: 'doc', id: 'owners/index' },
      items: ['owners/install', 'owners/keep-stock', 'owners/apps', 'owners/copying-apps', 'owners/going-back', 'owners/faq'],
    },
    {
      type: 'category', label: 'For developers', collapsed: false,
      items: ['developers/tutorial', 'developers/sdk', 'developers/tools', 'developers/hardware'],
    },
  ],
};

export default sidebars;
