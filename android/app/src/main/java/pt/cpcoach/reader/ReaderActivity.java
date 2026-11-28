package pt.cpcoach.reader;

import android.app.Activity;
import android.os.Bundle;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

/** Shows one problem: the saved copy when there is one, otherwise the Codeforces page, which is then saved. */
public class ReaderActivity extends Activity {
    private WebView view;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        String id = getIntent().getStringExtra("id"), url = getIntent().getStringExtra("url");
        view = new WebView(this);
        Pages.configure(view);
        setContentView(view);
        if (Pages.saved(this, id)) {
            view.getSettings().setJavaScriptEnabled(false);
            view.setWebViewClient(new WebViewClient());
            view.loadUrl("file://" + Pages.file(this, id).getPath());
        } else {
            view.setWebViewClient(new Saver(id, saved -> Toast.makeText(this, saved ? "Guardado para ler sem Internet" : "Não foi possível guardar", Toast.LENGTH_SHORT).show()));
            view.loadUrl(url);
        }
    }

    @Override
    public void onBackPressed() {
        if (view.canGoBack()) view.goBack(); else super.onBackPressed();
    }
}
