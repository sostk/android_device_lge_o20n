package org.o20n.tv;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.View;
import android.view.accessibility.CaptioningManager;

import java.util.ArrayList;
import java.util.List;

/** Draws the subtitles over the picture, at the place and in the colours the channel wants. */
final class SubtitleView extends View {
    /** Teletext's page lies inside the edge that old televisions didn't show. */
    private static final float EDGE_X = 0.1f, EDGE_Y = 0.05f, SIZE = 0.8f, TALL = 0.68f;
    private static final int BEHIND = 0xe0000000;

    private final Paint mText = new Paint(Paint.ANTI_ALIAS_FLAG), mBehind = new Paint(), mSmooth = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final CaptioningManager mCaptions;
    private SubtitleOut.Page mPage = SubtitleOut.Page.EMPTY;
    private List<Bitmap> mBitmaps = List.of();

    SubtitleView(Context context) {
        super(context);
        mCaptions = context.getSystemService(CaptioningManager.class);
        mText.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        mBehind.setColor(BEHIND);
    }

    /** Main thread. */
    void show(SubtitleOut.Page page) {
        if (page.pictures().isEmpty() && page.equals(mPage)) return;
        mPage = page;
        List<Bitmap> bitmaps = new ArrayList<>();
        for (DvbSub.Picture p : page.pictures()) bitmaps.add(Bitmap.createBitmap(p.points(), p.width(), p.height(), Bitmap.Config.ARGB_8888));
        mBitmaps = bitmaps;
        invalidate();
    }

    @Override
    protected void onDraw(Canvas c) {
        for (int i = 0; i < mBitmaps.size(); i++) {
            DvbSub.Picture p = mPage.pictures().get(i);
            float x = getWidth() / (float) mPage.width(), y = getHeight() / (float) mPage.height();
            c.drawBitmap(mBitmaps.get(i), new Rect(0, 0, p.width(), p.height()),
                    new RectF(p.x() * x, p.y() * y, (p.x() + p.width()) * x, (p.y() + p.height()) * y), mSmooth);
        }
        float larger = mCaptions == null ? 1 : Math.max(0.5f, Math.min(1.5f, mCaptions.getFontScale()));
        for (Teletext.Line line : mPage.lines()) line(c, line, larger);
    }

    private void line(Canvas c, Teletext.Line line, float larger) {
        float row = getHeight() * (1 - 2 * EDGE_Y) / Teletext.ROWS, column = getWidth() * (1 - 2 * EDGE_X) / Teletext.COLUMNS;
        float height = line.tall() ? 2 * row : row;
        mText.setTextSize(height * (line.tall() ? TALL : SIZE) * larger);
        float width = 0;
        for (Teletext.Part p : line.parts()) width += mText.measureText(p.text());
        float most = getWidth() * (1 - EDGE_X);
        if (width > most) {
            mText.setTextSize(mText.getTextSize() * most / width);
            width = most;
        }
        // the letters are not all as wide as in teletext, so around the middle of where the line belongs
        float middle = getWidth() * EDGE_X + (line.from() + line.to()) / 2f * column, space = height * 0.2f;
        float x = Math.max(space, Math.min(getWidth() - width - space, middle - width / 2)), top = getHeight() * EDGE_Y + line.row() * row;
        c.drawRect(x - space, top, x + width + space, top + height, mBehind);
        Paint.FontMetrics m = mText.getFontMetrics();
        float y = top + (height - m.ascent - m.descent) / 2;
        for (Teletext.Part p : line.parts()) {
            mText.setColor(p.colour());
            c.drawText(p.text(), x, y, mText);
            x += mText.measureText(p.text());
        }
    }
}
