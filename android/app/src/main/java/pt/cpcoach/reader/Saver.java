package pt.cpcoach.reader;

import android.os.Handler;
import android.os.Looper;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import java.io.File;

/** Saves a Codeforces problem page for offline reading once its statement is on screen. */
class Saver extends WebViewClient {
    interface Done { void done(boolean saved); }

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final String id;
    private final Done done;
    private boolean finished;

    Saver(String id, Done done) {
        this.id = id;
        this.done = done;
    }

    /** Stops this save: the web view is about to load another problem. */
    void cancel() { finished = true; }

    @Override
    public void onPageFinished(WebView view, String url) {
        // the formulas are drawn by a script after the page loads; an anti-bot check page has no statement and reloads
        handler.postDelayed(() -> view.evaluateJavascript(Pages.CLEAN, answer -> {
            if (finished || answer == null || !answer.contains("ok")) return;
            finished = true;
            File target = Pages.file(view.getContext(), id);
            File temporary = new File(target.getPath() + ".tmp");
            view.saveWebArchive(temporary.getPath(), false, path -> done.done(path != null && temporary.length() > 0 && temporary.renameTo(target)));
        }), 2500);
    }
}
