package org.o20n.tv;

import android.content.Context;
import android.media.tv.TvInputManager;
import android.media.tv.TvInputService;
import android.media.tv.TvTrackInfo;
import android.net.Uri;
import android.util.Log;
import android.view.Surface;

import java.util.ArrayList;
import java.util.List;

/** The antenna socket for Android's TV input framework: the Live TV app shows it. */
public class AntennaService extends TvInputService {
    @Override
    public Session onCreateSession(String inputId) {
        return new AntennaSession(this);
    }

    private static final class AntennaSession extends Session implements Player.Events {
        private final Context mContext;
        private final Player mPlayer;
        private List<TvTrackInfo> mTracks = new ArrayList<>();
        private String mSoundTrack;
        private Frames.Shape mShape;
        private int mVideoPid = -1;

        AntennaSession(Context context) {
            super(context);
            mContext = context;
            mPlayer = new Player(context, this);
        }

        @Override
        public boolean onSetSurface(Surface surface) {
            mPlayer.surface(surface);
            return true;
        }

        @Override
        public void onSetStreamVolume(float volume) {
            mPlayer.volume(volume);
        }

        @Override
        public boolean onTune(Uri uri) {
            List<Channel> found = Channel.all(mContext, uri);
            if (found.isEmpty()) {
                Log.e(Tuner.TAG, "no such channel: " + uri);
                notifyVideoUnavailable(TvInputManager.VIDEO_UNAVAILABLE_REASON_UNKNOWN);
                return false;
            }
            synchronized (this) {
                mShape = null;
            }
            notifyVideoUnavailable(TvInputManager.VIDEO_UNAVAILABLE_REASON_TUNING);
            mPlayer.play(found.get(0));
            notifyContentAllowed();
            return true;
        }

        @Override
        public boolean onSelectTrack(int type, String id) {
            if (type != TvTrackInfo.TYPE_AUDIO || id == null) return false;
            mPlayer.sound(Integer.parseInt(id));
            return true;
        }

        @Override
        public void onSetCaptionEnabled(boolean enabled) {}

        @Override
        public void onRelease() {
            mPlayer.release();
        }

        @Override
        public synchronized void tracks(List<Si.Stream> streams, int sound) {
            mTracks = new ArrayList<>();
            mVideoPid = -1;
            mSoundTrack = sound < 0 ? null : "" + sound;
            for (Si.Stream s : streams) {
                if (s.video()) {
                    if (mVideoPid < 0) mVideoPid = s.pid;
                    continue;
                }
                TvTrackInfo.Builder t = new TvTrackInfo.Builder(TvTrackInfo.TYPE_AUDIO, "" + s.pid)
                        .setAudioChannelCount(2).setAudioDescription(s.description);
                if (!s.language.isEmpty()) t.setLanguage(s.language);
                mTracks.add(t.build());
            }
            tellTracks();
        }

        @Override
        public synchronized void shape(Frames.Shape shape) {
            mShape = shape;
            tellTracks();
        }

        private void tellTracks() {
            List<TvTrackInfo> all = new ArrayList<>(mTracks);
            if (mVideoPid >= 0) {
                TvTrackInfo.Builder t = new TvTrackInfo.Builder(TvTrackInfo.TYPE_VIDEO, "" + mVideoPid);
                if (mShape != null) {
                    t.setVideoWidth(mShape.width).setVideoHeight(mShape.height).setVideoPixelAspectRatio(mShape.point).setVideoFrameRate(25);
                }
                all.add(t.build());
            }
            notifyTracksChanged(all);
            if (mVideoPid >= 0) notifyTrackSelected(TvTrackInfo.TYPE_VIDEO, "" + mVideoPid);
            notifyTrackSelected(TvTrackInfo.TYPE_AUDIO, mSoundTrack);
        }

        @Override
        public void playing(boolean video) {
            if (video) notifyVideoAvailable();
            else notifyVideoUnavailable(TvInputManager.VIDEO_UNAVAILABLE_REASON_AUDIO_ONLY);
        }

        @Override
        public void trouble(Player.Trouble t) {
            Log.w(Tuner.TAG, "trouble: " + t);
            notifyVideoUnavailable(switch (t) {
                case NO_SIGNAL -> TvInputManager.VIDEO_UNAVAILABLE_REASON_WEAK_SIGNAL;
                case NO_TUNER -> TvInputManager.VIDEO_UNAVAILABLE_REASON_NOT_CONNECTED;
                default -> TvInputManager.VIDEO_UNAVAILABLE_REASON_UNKNOWN;
            });
        }

        @Override
        public void taken() {
            notifyVideoUnavailable(TvInputManager.VIDEO_UNAVAILABLE_REASON_INSUFFICIENT_RESOURCE);
        }
    }
}
