package pt.cpcoach.reader;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.View;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

import java.util.ArrayDeque;

/** The queue of frozen problem sets. The screen itself is assets/index.html; this class opens and saves statements. */
public class MainActivity extends Activity {
    private WebView page, loader;
    private final ArrayDeque<String[]> pending = new ArrayDeque<>();
    private boolean loading;
    private Saver current;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        FrameLayout root = new FrameLayout(this);
        loader = new WebView(this); // off-screen: downloads statements for offline reading
        Pages.configure(loader);
        loader.setVisibility(View.INVISIBLE);
        root.addView(loader);
        page = new WebView(this);
        Pages.configure(page);
        page.getSettings().setBuiltInZoomControls(false);
        page.getSettings().setAllowUniversalAccessFromFileURLs(true); // the bundled page calls Firebase and the Codeforces API
        page.setWebViewClient(new WebViewClient());
        page.setWebChromeClient(new WebChromeClient()); // without one, confirm() answers false without asking
        page.addJavascriptInterface(new Bridge(), "Android");
        root.addView(page);
        setContentView(root);
        page.loadUrl("file:///android_asset/index.html");
    }

    @Override
    protected void onResume() {
        super.onResume();
        page.evaluateJavascript("window.refresh && refresh()", null);
    }

    private void next() {
        if (loading) return;
        String[] item;
        do { item = pending.poll(); } while (item != null && Pages.saved(this, item[0]));
        if (item == null) return;
        loading = true;
        String id = item[0];
        Saver[] saver = new Saver[1];
        saver[0] = new Saver(id, saved -> {
            if (current != saver[0]) return;
            current = null;
            loading = false;
            page.evaluateJavascript("window.refresh && refresh()", null);
            next();
        });
        current = saver[0];
        loader.setWebViewClient(current);
        loader.loadUrl(item[1]);
        loader.postDelayed(() -> { // no statement appeared (no network, anti-bot check): opening the problem tries again
            if (current == saver[0]) { current.cancel(); current = null; loader.stopLoading(); loading = false; next(); }
        }, 30000);
    }

    private class Bridge {
        @JavascriptInterface
        public boolean saved(String id) {
            return Pages.saved(MainActivity.this, id);
        }

        @JavascriptInterface
        public void save(String id, String url) {
            runOnUiThread(() -> { pending.add(new String[] {id, url}); next(); });
        }

        /** Deletes the saved statements of problems that left the queue. */
        @JavascriptInterface
        public void keep(String ids) {
            java.util.Set<String> names = new java.util.HashSet<>();
            for (String id : ids.split(",")) names.add(Pages.file(MainActivity.this, id).getName());
            java.io.File[] files = Pages.file(MainActivity.this, "x").getParentFile().listFiles();
            if (files != null) for (java.io.File file : files) if (!names.contains(file.getName())) file.delete();
        }

        @JavascriptInterface
        public void open(String id, String url) {
            startActivity(new Intent(MainActivity.this, ReaderActivity.class).putExtra("id", id).putExtra("url", url));
        }
    }
}
