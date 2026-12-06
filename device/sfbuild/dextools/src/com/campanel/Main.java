package com.campanel;

import android.media.MediaPlayer;
import android.os.Looper;

/**
 * 后台音乐播放器：通过 app_process 启动，不依赖任何 App。
 * MediaPlayer 的异步回调依赖线程 Looper，因此主线程必须 prepare()/loop()。
 */
public class Main {
    public static void main(String[] args) {
        // MediaPlayer 依赖 Looper：必须先为当前线程初始化
        Looper.prepare();

        String path = "/data/local/tmp/campanel/audio.mp3";
        if (args.length > 0 && args[0] != null && args[0].length() > 0) {
            path = args[0];
        }
        System.out.println("[campanel] MediaPlayer init, source=" + path);

        try {
            final MediaPlayer mp = new MediaPlayer();
            mp.setDataSource(path);
            mp.setLooping(true);
            mp.setOnPreparedListener(new MediaPlayer.OnPreparedListener() {
                @Override
                public void onPrepared(MediaPlayer player) {
                    player.start();
                    System.out.println("[campanel] playback started");
                }
            });
            mp.setOnErrorListener(new MediaPlayer.OnErrorListener() {
                @Override
                public boolean onError(MediaPlayer player, int what, int extra) {
                    System.out.println("[campanel] onError what=" + what + " extra=" + extra);
                    return false;
                }
            });
            mp.prepareAsync();
        } catch (Throwable t) {
            System.out.println("[campanel] init failed: " + t);
        }

        // 保持线程存活并驱动 MediaPlayer 回调
        Looper.loop();
    }
}
