package pt.cpcoach.reader;

import android.content.Context;
import android.webkit.WebSettings;
import android.webkit.WebView;

import java.io.File;

/** Problem statements saved on the phone as web archives, one file per problem. */
final class Pages {
    /** Leaves only the statement on a Codeforces problem page and fits it to the phone; answers "ok" when there is one. */
    static final String CLEAN = "(function(){"
            + "var p=document.querySelector('.problem-statement');if(!p)return 'no';"
            + "if(!document.getElementById('cp-reader')){"
            + "var box=document.createElement('div');box.className='ttypography';box.style.padding='10px 12px';box.appendChild(p);"
            + "document.body.innerHTML='';document.body.appendChild(box);"
            + "var s=document.createElement('style');s.id='cp-reader';"
            + "s.textContent='html,body{min-width:0!important;width:auto!important;max-width:100%!important;margin:0!important;background:#fff!important}"
            + "body{padding:10px 12px!important;overflow-x:hidden}.ttypography{margin:0!important}"
            + ".problem-statement{font-size:16px!important;margin:0!important;overflow-wrap:break-word}"
            + ".problem-statement .header{margin-bottom:1em}"
            + ".problem-statement pre{white-space:pre-wrap!important;word-break:break-word}"
            + ".problem-statement img{max-width:100%!important;height:auto!important}"
            + ".problem-statement table{display:block;max-width:100%;overflow-x:auto}"
            + ".problem-statement .MathJax_Display,.problem-statement .MJXc-display{overflow-x:auto;overflow-y:hidden}';"
            + "document.body.appendChild(s);"
            + "var m=document.querySelector('meta[name=viewport]');if(!m){m=document.createElement('meta');m.name='viewport';document.head.appendChild(m);}"
            + "m.content='width=device-width, initial-scale=1';}"
            + "return 'ok';})()";

    private Pages() {}

    static File file(Context context, String id) {
        File folder = new File(context.getFilesDir(), "pages");
        folder.mkdirs();
        return new File(folder, id.replaceAll("[^A-Za-z0-9]", "_") + ".mht");
    }

    static boolean saved(Context context, String id) {
        return file(context, id).length() > 0;
    }

    static void configure(WebView view) {
        WebSettings settings = view.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setAllowFileAccess(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);
    }
}
