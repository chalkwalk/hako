// SPDX-License-Identifier: MIT
import type { ReactNode } from 'react';
import Link from '@docusaurus/Link';
import Layout from '@theme/Layout';
import styles from './index.module.css';

const features = [
  {
    title: 'Try apps, risk nothing',
    body: 'Flash the loader once with the unit’s own SYSTEM UPDATE. Apps are files on its disk or a USB stick; with your own copy of Sonicware’s firmware, the launcher starts the stock instrument too.',
  },
  {
    title: 'From your computer in a second',
    body: 'Run a build straight into the unit’s memory over USB MIDI, nothing written. Three clicks of the power button and you are back at the menu.',
  },
  {
    title: 'Plain C, the whole machine',
    body: 'A 372 MHz floating-point DSP, 64 MB of RAM, a screen, 37 keys and buttons, five encoders, stereo audio, USB. Headers you can read in an evening; no operating system in the way.',
  },
];

export default function Home(): ReactNode {
  return (
    <Layout description="Hako: a firmware platform for the Sonicware ELZ_1. Unofficial.">
      <header className={styles.hero}>
        <img className={styles.word} src="/img/hako.png" alt="Hako" />
        <p className={styles.tagline}>a firmware platform for the Sonicware ELZ_1</p>
        <p className={styles.small}>Unofficial: not by, affiliated with or supported by Sonicware.</p>
        <div className={styles.buttons}>
          <Link className="button button--primary button--lg" to="/docs/owners">I have an ELZ_1</Link>
          <Link className="button button--secondary button--lg" to="/docs/tutorial">I want to write an app</Link>
        </div>
      </header>
      <section className={styles.screens}>
        <figure>
          <img src="/img/screens/splash.png" alt="Hako starting on the ELZ_1" width={240} height={320} />
          <figcaption>Hako starting on the ELZ_1</figcaption>
        </figure>
        <figure>
          <img src="/img/screens/launcher.png" alt="The launcher's menu: Shuttle the default, STOCK, and an app on a USB stick" width={240} height={320} />
          <figcaption>The launcher: apps on the unit and on a USB stick</figcaption>
        </figure>
      </section>
      <main className={styles.features}>
        {features.map((f) => (
          <div key={f.title}>
            <h3>{f.title}</h3>
            <p>{f.body}</p>
          </div>
        ))}
      </main>
    </Layout>
  );
}
