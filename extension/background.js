// Tells the Media Remote helper which site makes sound in this browser.
//
// A Chromium browser (Chrome, Brave, Edge) gives the desktop the title and
// the artist of what plays, but not the address. The helper needs the site to
// pick the look of the board's screen (helper/media_remote.py). Only the host
// name of the tab that makes sound leaves the browser, and it goes only to
// the helper on this computer.
const HELPER = "http://127.0.0.1:47616/playing";
const REPEAT = "repeat";

async function report(tab) {
  let host = "";
  try {
    host = new URL(tab.url).hostname;
  } catch {
    // A tab without an address the extension may read.
  }
  if (!host) return;
  await chrome.storage.session.set({ tabId: tab.id });
  try {
    await fetch(HELPER, { method: "POST", body: JSON.stringify({ host }) });
  } catch {
    // The helper does not run.
  }
}

// Of the tabs that make sound, the one reported last, else any of them.
async function reportAudible() {
  const tabs = await chrome.tabs.query({ audible: true });
  if (!tabs.length) return;
  const { tabId } = await chrome.storage.session.get("tabId");
  await report(tabs.find((tab) => tab.id === tabId) ?? tabs[0]);
}

chrome.tabs.onUpdated.addListener((tabId, change, tab) => {
  // The tab starts to make sound, or goes to another page while it does.
  if (change.audible === true || (change.url && tab.audible)) report(tab);
  // The tab went silent: another one may still make sound.
  else if (change.audible === false) reportAudible();
});

// The helper may start after the sound did, so the report repeats.
function start() {
  chrome.alarms.create(REPEAT, { periodInMinutes: 0.5 });
  reportAudible();
}
chrome.runtime.onInstalled.addListener(start);
chrome.runtime.onStartup.addListener(start);
chrome.alarms.onAlarm.addListener(reportAudible);
