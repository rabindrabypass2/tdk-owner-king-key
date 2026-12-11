package com.tdkowner.kingkey;

import android.annotation.SuppressLint;
import android.content.DialogInterface;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.net.Uri;
import android.net.http.SslError;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.webkit.CookieManager;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.SslErrorHandler;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.LinearLayout;
import android.widget.ProgressBar;

import androidx.annotation.Keep;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import androidx.webkit.WebSettingsCompat;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;

import java.util.Collections;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public class MainActivity extends AppCompatActivity {

    private WebView webView;
    private ProgressBar progressBar;
    private LinearLayout lockOverlay;

    private boolean awaitingTelegramReturn = false;
    private String chromeSpoofJs = "";
    private boolean mainFrameError = false;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private Runnable pendingInjectRunnable;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        enableFullscreen();
        setContentView(R.layout.activity_main);

        webView = findViewById(R.id.webView);
        progressBar = findViewById(R.id.progressBar);
        lockOverlay = findViewById(R.id.lockOverlay);

        NativeGate.nReset();
        setupWebView();
        showGateLocked();
    }

    @Override
    protected void onResume() {
        super.onResume();
        awaitingTelegramReturn = false;
    }

    @Override
    protected void onRestart() {
        super.onRestart();
        if (!awaitingTelegramReturn && NativeGate.nOk()) {
            NativeGate.nReset();
            cancelPendingInject();
            if (webView != null) {
                webView.stopLoading();
                webView.loadUrl("about:blank");
            }
            showGateLocked();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            enableFullscreen();
        }
    }

    private void showGateLocked() {
        if (webView != null) {
            webView.setVisibility(View.GONE);
        }
        if (lockOverlay != null) {
            lockOverlay.setVisibility(View.VISIBLE);
        }
        NativeGate.nShow(this);
    }

    private void enableFullscreen() {
        Window window = getWindow();
        if (window == null) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = window.getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(lp);
        }
        WindowCompat.setDecorFitsSystemWindows(window, false);
        WindowInsetsControllerCompat controller = WindowCompat.getInsetsController(window, window.getDecorView());
        if (controller != null) {
            controller.setSystemBarsBehavior(WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            controller.hide(WindowInsetsCompat.Type.systemBars());
        }
    }

    @Keep
    public View.OnClickListener makeActionClickListener(final int actionCode) {
        return v -> NativeGate.nAct(MainActivity.this, actionCode);
    }

    @Keep
    public DialogInterface.OnKeyListener makeBackKeyListener() {
        return (dialog, keyCode, event) -> {
            if (keyCode == KeyEvent.KEYCODE_BACK && event.getAction() == KeyEvent.ACTION_UP) {
                NativeGate.nBack(MainActivity.this);
                return true;
            }
            return false;
        };
    }

    @Keep
    public boolean openExternalUrl(String url) {
        if (url == null || url.isEmpty()) return false;
        try {
            awaitingTelegramReturn = true;
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
            return true;
        } catch (Exception e) {
            awaitingTelegramReturn = false;
            return false;
        }
    }

    @Keep
    public void onGateUnlocked(String targetUrl) {
        enableFullscreen();
        if (lockOverlay != null) {
            lockOverlay.setVisibility(View.GONE);
        }
        if (webView != null && targetUrl != null && !targetUrl.isEmpty()) {
            webView.setVisibility(View.VISIBLE);
            webView.loadUrl(targetUrl);
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private void setupWebView() {
        webView.setBackgroundColor(Color.BLACK);

        String cleanUa = getRealWebViewCleanUa();
        chromeSpoofJs = buildChromeSpoofJs();

        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setUseWideViewPort(true);
        settings.setLoadWithOverviewMode(true);
        settings.setSupportZoom(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);
        settings.setAllowFileAccess(true);
        settings.setAllowContentAccess(true);
        settings.setLoadsImagesAutomatically(true);
        settings.setSupportMultipleWindows(true);
        settings.setJavaScriptCanOpenWindowsAutomatically(true);
        settings.setCacheMode(WebSettings.LOAD_DEFAULT);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_ALWAYS_ALLOW);
        settings.setUserAgentString(cleanUa);

        if (WebViewFeature.isFeatureSupported(WebViewFeature.REQUESTED_WITH_HEADER_ALLOW_LIST)) {
            WebSettingsCompat.setRequestedWithHeaderOriginAllowList(settings, Collections.emptySet());
        }

        if (WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT)) {
            WebViewCompat.addDocumentStartJavaScript(webView, chromeSpoofJs, Collections.singleton("*"));
        }

        CookieManager cookieManager = CookieManager.getInstance();
        cookieManager.setAcceptCookie(true);
        cookieManager.setAcceptThirdPartyCookies(webView, true);

        webView.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onCreateWindow(WebView view, boolean isDialog, boolean isUserGesture, android.os.Message resultMsg) {
                if (!NativeGate.nOk() || resultMsg == null || view == null) return false;
                final WebView tempWebView = new WebView(view.getContext());
                final boolean[] handled = new boolean[]{false};
                tempWebView.setWebViewClient(new WebViewClient() {
                    private void routeOnce(String u) {
                        if (handled[0] || u == null || u.isEmpty() || "about:blank".equals(u)) return;
                        handled[0] = true;
                        handlePopupUrl(u);
                        tempWebView.stopLoading();
                        tempWebView.destroy();
                    }

                    @Override
                    public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest req) {
                        String u = req != null && req.getUrl() != null ? req.getUrl().toString() : "";
                        routeOnce(u);
                        return true;
                    }

                    @Override
                    public boolean shouldOverrideUrlLoading(WebView v, String u) {
                        routeOnce(u);
                        return true;
                    }

                    @Override
                    public void onPageStarted(WebView v, String u, Bitmap favicon) {
                        routeOnce(u);
                    }
                });
                WebView.WebViewTransport transport = (WebView.WebViewTransport) resultMsg.obj;
                transport.setWebView(tempWebView);
                resultMsg.sendToTarget();
                return true;
            }

            @Override
            public void onProgressChanged(WebView view, int newProgress) {
                if (!NativeGate.nOk()) return;
                if (newProgress < 100) {
                    progressBar.setVisibility(View.VISIBLE);
                    progressBar.setProgress(newProgress);
                } else {
                    progressBar.setVisibility(View.GONE);
                }
                if (newProgress >= 1) {
                    injectChromeSpoof(view);
                }
                if (newProgress >= 50) {
                    injectBypassScript();
                }
            }

            @Override
            public boolean onJsAlert(WebView view, String url, String message, JsResult result) {
                result.confirm();
                return true;
            }

            @Override
            public boolean onJsConfirm(WebView view, String url, String message, JsResult result) {
                result.confirm();
                return true;
            }

            @Override
            public boolean onJsPrompt(WebView view, String url, String message, String defaultValue, JsPromptResult result) {
                result.confirm();
                return true;
            }
        });

        webView.setWebViewClient(new WebViewClient() {
            @SuppressLint("WebViewClientOnReceivedSslError")
            @Override
            public void onReceivedSslError(WebView view, SslErrorHandler sslHandler, SslError error) {
                sslHandler.proceed();
            }

            @Override
            public void onPageStarted(WebView view, String url, Bitmap favicon) {
                if (!NativeGate.nOk()) {
                    view.stopLoading();
                    return;
                }
                cancelPendingInject();
                mainFrameError = false;
                if (url != null && !"about:blank".equals(url)) {
                    injectChromeSpoof(view);
                    injectBypassScript();
                }
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                progressBar.setVisibility(View.GONE);
                cancelPendingInject();
                if (!NativeGate.nOk() || url == null || "about:blank".equals(url) || mainFrameError) {
                    return;
                }
                injectChromeSpoof(view);
                injectBypassScript();
                final String finishedUrl = url;
                pendingInjectRunnable = () -> {
                    if (!NativeGate.nOk() || webView == null || mainFrameError) return;
                    String cur = webView.getUrl();
                    if (cur != null && cur.equals(finishedUrl)) {
                        injectBypassScript();
                    }
                };
                handler.postDelayed(pendingInjectRunnable, 1500);
            }

            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                String url = request != null && request.getUrl() != null ? request.getUrl().toString() : "";
                return handleNavigation(view, url);
            }

            @Override
            public boolean shouldOverrideUrlLoading(WebView view, String url) {
                return handleNavigation(view, url);
            }

            @Override
            public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (request != null && request.isForMainFrame()) {
                    mainFrameError = true;
                    cancelPendingInject();
                }
            }
        });
    }

    private String getRealWebViewChromeVersion() {
        try {
            String defUa = WebSettings.getDefaultUserAgent(this);
            Matcher m = Pattern.compile("Chrome/(\\d+\\.\\d+\\.\\d+\\.\\d+)").matcher(defUa);
            if (m.find()) return m.group(1);
        } catch (Exception ignored) {}
        return "131.0.6778.135";
    }

    private String getRealWebViewCleanUa() {
        try {
            String baseUa = WebSettings.getDefaultUserAgent(this);
            return baseUa.replace("; wv", "").replaceAll("Version/\\d+\\.\\d+\\s*", "").replaceAll("\\s{2,}", " ").trim();
        } catch (Exception ignored) {}
        return "Mozilla/5.0 (Linux; Android 14; Pixel 8 Pro) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.6778.135 Mobile Safari/537.36";
    }

    private String buildChromeSpoofJs() {
        String realVer = getRealWebViewChromeVersion();
        String majorVer = realVer.contains(".") ? realVer.substring(0, realVer.indexOf('.')) : "131";
        String androidVer = String.valueOf(Build.VERSION.RELEASE != null ? Build.VERSION.RELEASE : "14").replace("'", "");
        String model = (Build.MODEL != null ? Build.MODEL : "Pixel 8").replace("'", "");
        return "(function(){" +
                "try{" +
                "if(!window.chrome){" +
                "window.chrome={" +
                "runtime:{id:undefined,connect:function(){},sendMessage:function(){},onMessage:{addListener:function(){}}}," +
                "loadTimes:function(){return{requestTime:0,startLoadTime:0,commitLoadTime:0,finishDocumentLoadTime:0,finishLoadTime:0,firstPaintTime:0,navigationType:'Other',wasFetchedViaSpdy:false,wasNpnNegotiated:false,npnNegotiatedProtocol:'',wasAlternateProtocolAvailable:false,connectionInfo:'http/1.1'};}," +
                "csi:function(){return{startE:Date.now(),onloadT:Date.now(),pageT:0,tran:15};}," +
                "app:{isInstalled:false,getDetails:function(){},getIsInstalled:function(){},installState:function(){},runningState:function(){return 'cannot_run';}},tabs:{}" +
                "};}" +
                "if(typeof window.Notification==='undefined'){window.Notification=function(){};window.Notification.permission='default';window.Notification.requestPermission=function(){return Promise.resolve('default');};}" +
                "if(window.__fp_applied)return;" +
                "window.__fp_applied=true;" +
                "if(navigator.webdriver===true){try{Object.defineProperty(navigator,'webdriver',{get:function(){return false;},configurable:true});}catch(e){}}" +
                "try{var _uad={brands:[{brand:'Chromium',version:'" + majorVer + "'},{brand:'Google Chrome',version:'" + majorVer + "'},{brand:'Not?A_Brand',version:'99'}],mobile:true,platform:'Android',getHighEntropyValues:function(hints){return Promise.resolve({brands:this.brands,mobile:true,platform:'Android',platformVersion:'" + androidVer + "',model:'" + model + "',uaFullVersion:'" + realVer + "',architecture:'',bitness:'',wow64:false});},toJSON:function(){return{brands:this.brands,mobile:true,platform:'Android'};}};Object.defineProperty(navigator,'userAgentData',{get:function(){return _uad;},configurable:true});}catch(e){}" +
                "}catch(ex){}" +
                "})();";
    }

    private void injectChromeSpoof(WebView view) {
        if (view != null && !chromeSpoofJs.isEmpty()) {
            view.evaluateJavascript(chromeSpoofJs, null);
        }
    }

    private void cancelPendingInject() {
        if (pendingInjectRunnable != null) {
            handler.removeCallbacks(pendingInjectRunnable);
            pendingInjectRunnable = null;
        }
    }

    private boolean isKnownRogueAdUrl(String url) {
        if (url == null) return false;
        String l = url.toLowerCase(Locale.ROOT);
        return l.contains("omg10.com") || l.contains("popads")
                || l.contains("adsterra") || l.contains("monetag")
                || l.contains("exoclick") || l.contains("hilltopads")
                || l.contains("propellerads") || l.contains("clickadu")
                || l.contains("trafficjunky");
    }

    private boolean handleNavigation(WebView view, String url) {
        if (!NativeGate.nOk() || url == null || url.isEmpty() || isKnownRogueAdUrl(url)) {
            return true;
        }
        String lower = url.toLowerCase(Locale.ROOT);
        if (lower.startsWith("https://t.me/") || lower.startsWith("http://t.me/") || lower.startsWith("tg://")) {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                return true;
            } catch (Exception ignored) {
                return true;
            }
        }
        if (lower.startsWith("intent://")) {
            try {
                Intent intent = Intent.parseUri(url, Intent.URI_INTENT_SCHEME);
                String fallbackUrl = intent.getStringExtra("browser_fallback_url");
                if (fallbackUrl != null && !fallbackUrl.isEmpty()) {
                    view.loadUrl(fallbackUrl);
                    return true;
                }
            } catch (Exception ignored) {}
            try {
                String raw = url.substring("intent://".length());
                int hashIdx = raw.indexOf("#Intent;");
                if (hashIdx != -1) raw = raw.substring(0, hashIdx);
                String scheme = lower.contains("scheme=http;") ? "http" : "https";
                if (!raw.isEmpty()) {
                    view.loadUrl(scheme + "://" + raw);
                    return true;
                }
            } catch (Exception ignored) {}
            return true;
        }
        return !(lower.startsWith("http://") || lower.startsWith("https://"));
    }

    private void handlePopupUrl(String url) {
        if (!NativeGate.nOk() || webView == null || url == null || url.isEmpty()) return;
        if (!handleNavigation(webView, url)) {
            webView.loadUrl(url);
        }
    }

    private void injectBypassScript() {
        if (!NativeGate.nOk() || webView == null) return;
        String js = NativeGate.nJs(this);
        if (js != null && !js.isEmpty()) {
            webView.evaluateJavascript(js, null);
        }
    }

    @Override
    protected void onDestroy() {
        cancelPendingInject();
        handler.removeCallbacksAndMessages(null);
        NativeGate.nReset();
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        if (!NativeGate.nOk()) {
            NativeGate.nBack(this);
            return;
        }
        if (webView != null && webView.canGoBack()) {
            webView.goBack();
        } else {
            super.onBackPressed();
        }
    }
}
