# Questions for counsel before RUDRA 1.0 is sold (roadmap 0.3)

> **3 Nov 2026: not being sent.** RUDRA is released free and open source
> (Apache 2.0), not sold, so these questions no longer gate a release. They are
> kept for reference. Two still matter for any distribution: the HEVC patent
> pools (question 8) and the Dolby Vision / HDR10+ names (question 9).

16 October 2026. Prepared by FXTD Studios. This is not legal advice: these
are the questions to send to counsel. Evidence sits in the repository's local
audits (docs/ai/).

1. **Netflix Open Content basis.** The current source folder offers CC BY 4.0
   (the AOM licence file beside the archives, and opencontent.netflix.com).
   An older README in the same folder lists NC-ND for Sparks, Meridian,
   Sol Levante and Nocturne.
   - May we rely on CC BY 4.0 for training, and for shipping values measured
     from these titles? The app's "BT.1886 shadows" curve holds per-code
     medians measured on Nocturne, Sol Levante and Cosmos Laundromat.
   - Should we ask Netflix for written confirmation? No (decided 30 Nov 2026, below).
   - **FXTD's position (30 Nov 2026):** RUDRA relies on the CC BY 4.0 licence
     Netflix offers today. Everything was downloaded in 2026, when the
     Open Content site, the CC BY 4.0 file beside the archives (27 May 2021)
     and the licence file inside the Nocturne download all said CC BY 4.0;
     the 2020 README was never updated and its NC-ND licence links no
     longer resolve. A CC BY grant cannot be revoked for material received
     under it, and of two licences offered the broader one may be used.
     Evidence: reports/fxtd_only_20261018/license_evidence/ and
     reports/license_evidence_20261130/ (same file hashes on both dates).
     Decided (Ahmed, 30 Nov 2026): FXTD uses the content under CC BY 4.0,
     as the Open Content site states, and gives the attribution that
     licence asks for wherever RUDRA shares material made from it: Section
     3(a)(1) — the creator (Netflix, Inc.) and any copyright notice
     supplied, a notice that the material is under CC BY 4.0 with a link to
     the licence, a note of its disclaimer of warranties, a link to the
     material, and what was changed; and, per Section 2(a)(6), nothing that
     implies Netflix endorses RUDRA. Netflix is not contacted.
2. **Cosmos Laundromat.** The original film is CC BY 3.0 (Blender
   Foundation) and the HDR re-grade is Netflix-provided. Is the attribution
   in NOTICE sufficient for both layers?
3. **Measured values against trained weights.** Does a 39-number curve
   measured from footage carry the licence conditions of that footage
   differently from trained model weights?
4. **HdM-HDR-2014 / HFR-2017.** Released weights v8 and earlier are
   non-commercial because of HdM's academic-only term. Confirm that the
   analytic app, which ships no weights by default, is unaffected, and that
   weights trained only on cleared sources would be.
5. **PanDORA** allows use for "any purpose, including academic research,
   education, and commercial research". Does that cover a commercial
   product?
6. **Linköping HDRv** is CC BY-SA 4.0. Does ShareAlike reach weights trained
   on it?
7. **LIVE-TMHDR** requires its copyright notice "in all copies of this
   database". What is owed if it is only used for training?
8. **HEVC.** The Windows package bundles the unmodified gyan.dev ffmpeg
   (GPLv3, run as a separate program) with x265. What is our patent-pool
   exposure when selling software that encodes HEVC?
9. **Dolby Vision and HDR10+ names.** RUDRA writes metadata files labelled
   for Dolby Vision (for `dovi_tool generate`) and HDR10+. May a commercial
   product name them so without certification or a licence?
10. **Code licence.** Since 16 Dec 2026 the code is AGPL-3.0-only (Apache 2.0
    from 29 Oct to 15 Dec; PolyForm Noncommercial 1.0.0 from 24 Sep to 29 Oct,
    Apache 2.0 before). NOTICE adds an AGPL section 7 permission for DirectML,
    Intel IPP ICV, the MSVC runtime and CUDA: is it enough for the Windows
    package to be passed on under the AGPL?
    Copies taken between 24 Sep and 29 Oct carry the PolyForm terms. Is
    anything owed to, or required of, people holding those copies, and do the
    LICENSE and NOTICE files cover the 1.0 models (RUDRA ACES 2, AI fill v3)
    being Apache 2.0 too?

## FXTD Studios datasets (5 Dec 2026)

Decided (Ahmed, 5 Dec 2026): the FXTD footage in the training mix is FXTD's own and may be used to train the models
FXTD ships. Outside FXTD it is named only "FXTD Studios datasets": public notes, model cards and credits name Netflix
Open Content, Poly Haven, ambientCG and the Blender Foundation (Cosmos Laundromat) with their licences, and FXTD
Studios datasets for the rest, never the productions behind them. The agreements and releases are kept by FXTD.
