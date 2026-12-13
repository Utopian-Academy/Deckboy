// pdf_import.hpp — turn a page-based document into stills, one per page.
//
// A slide deck belongs in a show as ORDINARY IMAGE CUES, rendered once at
// import and never touched again. That is not a shortcut, it is the reason to
// do it this way: nothing in a live show should depend on a document renderer
// being fast, or being present, or not deciding to reflow a page halfway
// through the keynote. Once the pages are stills they behave exactly like every
// other cue -- they take, they fade, they carry effects, they crossfade to the
// next one -- and the operator's clicker walks them with Page Down.
//
// EACH PLATFORM'S OWN ENGINE, no bundled library:
//
//   Windows  Windows.Data.Pdf, which is the renderer Edge uses.
//   macOS    CoreGraphics CGPDFDocument, which is the renderer Preview uses.
//   Linux    pdftoppm from poppler-utils, which is what the desktop already
//            renders PDFs with. The one platform where it is a subprocess, and
//            the one platform where the tool is reliably installed.
//
// Bundling a rasteriser instead would mean either an AGPL engine (MuPDF,
// Ghostscript), which Deckboy cannot link, or vendoring something the size of
// pdfium for a job the operating system already does well.
//
// WHAT THIS CANNOT DO, and no PDF-based route can: PowerPoint flattens every
// build to its final state on export and drops transitions entirely, so a deck
// that animates arrives here as static slides. Keynote can export one page per
// build stage, and those come through as one cue per stage, which is the
// behaviour an operator wants. For a PowerPoint deck that genuinely animates,
// capture it live with a window-source cue instead -- see the notes in
// CHANGES.md.

#ifndef DECKBOY_PLATFORM_PDF_IMPORT_HPP
#define DECKBOY_PLATFORM_PDF_IMPORT_HPP

#include "core/fs.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace deckboy::platform {

// Is this a document this module can turn into pages?
bool isPdfDocumentPath(const dbfs::path& path);

// A presentation that is NOT a PDF (.pptx, .ppt, .key, .odp). Nothing in this
// module can rasterise one directly -- they go through convertPresentationToPdf
// first. Kept as its own question so the app can treat them as a class.
bool isPresentationDocumentPath(const dbfs::path& path);

// ── Presentations, by way of the application that owns the format ───────────
//
// A .pptx is not a document format anyone should reimplement: it is a bag of
// XML whose meaning is whatever PowerPoint does with it, and a half-right
// renderer that puts a slide's type in the wrong place is worse on a show day
// than an honest refusal. So Deckboy does not render one. It asks whatever is
// already on the machine to export a PDF, and then rasterises that with the
// engine it already trusts.
//
// In preference order, per platform:
//
//   Windows  PowerPoint itself (COM), then LibreOffice.
//   macOS    Keynote for .key, then LibreOffice, then PowerPoint if present.
//   Linux    LibreOffice.
//
// PowerPoint before LibreOffice on Windows because a format's owner is the
// authority on it; LibreOffice before PowerPoint on macOS only for the formats
// PowerPoint does not own. Where none is installed the operator is told which
// to install, which is a better answer than "unsupported file".
//
// THE CAVEAT FROM ABOVE STILL HOLDS: exporting to PDF flattens builds and drops
// transitions. This makes the import work; it does not make an animated deck
// animate.
struct PresentationConversion {
  dbfs::path pdfPath;   // the PDF that was produced
  std::string converter;           // human-readable name of what did it
  std::string error;               // empty on success
  bool ok() const { return error.empty() && !pdfPath.empty(); }
};

// Is anything on this machine able to convert a presentation? `whyNot` is set
// to something an operator can act on when the answer is no.
bool presentationConvertAvailable(std::string& whyNot);

// What would convert a presentation here, one per line ("LibreOffice: <its
// path>" or "not found"), for --devices: which converter, and where.
std::string presentationConvertersReport();

// Export `source` to a PDF inside `outputDir` and return where it landed.
// Blocking, and slow enough to matter -- Office can take tens of seconds on a
// large deck -- so callers run it off the UI thread.
//
// `cancel`, when set, stops the converter it is running and returns "cancelled".
PresentationConversion convertPresentationToPdf(
  const dbfs::path& source, const dbfs::path& outputDir,
  const std::atomic<bool>* cancel = nullptr);

// A document that lives in the cloud and is not on this machine yet --
// OneDrive's "available online only". PowerPoint waits about a minute for one
// and gives up (E_ABORT), so the import downloads it first.
bool documentIsCloudOnly(const dbfs::path& path);

// Read the whole file once, which is what makes OneDrive (or any sync client)
// download it. `onProgress(bytesDone, bytesTotal)` is called as it goes.
bool readThroughDocument(const dbfs::path& path,
                         const std::function<void(std::uint64_t, std::uint64_t)>& onProgress,
                         const std::atomic<bool>* cancel, std::string& error);

struct PdfRasterResult {
  std::vector<std::string> pagePaths;   // in page order
  std::string error;                    // empty on success
  bool ok() const { return error.empty() && !pagePaths.empty(); }
};

// Render every page of `pdfPath` into `outputDir` as PNG, each page scaled to
// `targetWidthPixels` wide with its aspect kept, and return the files in order.
//
// A TARGET WIDTH, not a scale factor. The three engines measure a page in three
// different units -- WinRT reports device-independent pixels at 96dpi,
// CoreGraphics reports PDF points at 72dpi, pdftoppm wants a dpi -- so the same
// "2x" produced 1632px wide on Windows and 1224px on Linux for the same
// document. A deck must not import at a different resolution depending on which
// machine it was loaded on.
//
// This is the only place the resolution is decided. Once a page is a PNG the
// detail is gone, so it renders for the largest output the app supports rather
// than the one currently configured, which the operator may change afterwards.
//
// `onProgress(pageIndex, pageCount)` is called from THIS thread as it goes;
// callers running it in the background must marshal anything it touches.
PdfRasterResult rasterisePdf(const dbfs::path& pdfPath,
                             const dbfs::path& outputDir,
                             int targetWidthPixels,
                             const std::function<void(int, int)>& onProgress,
                             const std::atomic<bool>* cancel = nullptr);

#ifdef _WIN32
// The Windows rasteriser, run HERE rather than in a child process.
//
// rasterisePdf above spawns `Deckboy --pdf-render` and this is what that child
// calls. Deliberately not what the app calls: loading Windows.Data.Pdf into the
// show process makes the process crash on exit, for reasons written out in full
// at rasterisePdf in the .cpp. Use it directly only from a process that is
// about to end anyway.
PdfRasterResult rasterisePdfInProcess(const dbfs::path& pdfPath,
                                      const dbfs::path& outputDir,
                                      int targetWidthPixels,
                                      const std::function<void(int, int)>& onProgress);
#endif

// Whether this build can rasterise at all, and what to tell the operator when
// it cannot. On Linux this is "is pdftoppm installed"; elsewhere it is always
// available because the engine ships with the OS.
bool pdfRasterAvailable(std::string& whyNot);


// The speaker notes inside a .pptx, one entry per slide, empty where a slide
// has none. Returns a vector of exactly `slideCount` entries so the caller can
// index it by page without checking.
//
// A PowerPoint file is a ZIP with the notes as XML inside, which makes them the
// only per-slide notes that are machine-readable without a PDF parser. Google
// Slides exports .pptx too, so a deck exported to PDF for its fonts can keep
// its notes by sitting beside the .pptx it came from.
//
// Returns all-empty on a build without zlib, on a file that is not a ZIP, and
// on anything malformed: a deck that will not parse should cost its notes, not
// the import.
std::vector<std::string> slideNotesFromPptx(const dbfs::path& pptxPath,
                                            std::size_t slideCount);

// WHAT THE DECK WAS BUILT TO DO BETWEEN SLIDES.
//
// A PDF cannot carry this and never could, so converting a .pptx to PDF throws
// it away -- which is why the import has always produced a deck of stills that
// all cut. The transitions are still in the .pptx, though: each slide's XML
// carries a <p:transition> element, in the same ZIP this file already opens to
// read speaker notes. So it is not lost, only unread.
//
// Empty style means "the operator's deck default", not "cut" -- a deck with no
// transitions set should import the way the operator has their deck set up,
// not be forcibly flattened to cuts.
struct SlideTransition {
  std::string style;                 // a Deckboy transition token, or empty
  double seconds = -1.0;             // < 0 leaves the deck default
  double advanceAfterSeconds = -1.0; // < 0 = no automatic advance
};

std::vector<SlideTransition> slideTransitionsFromPptx(
  const dbfs::path& pptxPath, std::size_t slideCount);

}  // namespace deckboy::platform

#endif  // DECKBOY_PLATFORM_PDF_IMPORT_HPP
