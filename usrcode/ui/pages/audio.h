#ifndef AUDIO_H
#define AUDIO_H

#include <QWidget>
#include <QPixmap>

class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
class MediaButton;
class SeekBar;

/* 音频播放页（方案 E：磨砂大封面）
 *
 * 左侧一整块渐变封面，底部深色蒙版压白色标题与进度；右侧磨砂玻璃卡装歌单。
 * 背景渐变、光斑、封面、玻璃卡全部在构造时预渲染成 QPixmap：
 * 板端 6ULL 无 GPU，实时模糊/渐变代价太高，这里只在启动时画一次。
 * 运行期每帧只是几次贴图 + 文字，成本很低。
 *
 * 业务层是 usrcode/audio/：界面只往命令队列投递命令，每 200ms 读一次
 * 状态快照刷新显示，从不直接碰声卡与解码器。
 */
class Audio : public QWidget
{
public:
    explicit Audio(QWidget *parent = nullptr);
    ~Audio() override;

protected:
    void paintEvent(QPaintEvent *) override;
    void hideEvent(QHideEvent *) override;
    void showEvent(QShowEvent *) override;

private:
    void buildAssets(void);
    void buildLeftCard(void);
    void buildRightCard(void);
    void loadPlaylist(void);
    void refresh(void);
    void tickDot(void);

    void onPrev(void);
    void onPlay(void);
    void onNext(void);
    void onVolumeDown(void);
    void onVolumeUp(void);
    void onMode(void);
    void onTrackClicked(int row);

    void setPlayIcon(bool playing);

    QPixmap       m_backdrop;   /* 渐变背景 + 光斑 + 卡片投影 */
    QPixmap       m_cover;      /* 封面渐变 + 唱片 + 底部蒙版 */
    QPixmap       m_glass;      /* 右侧磨砂玻璃卡 */

    QLabel       *m_title;
    QLabel       *m_state;
    QLabel       *m_volPct;
    QLabel       *m_time;
    QPushButton  *m_btnMode;
    SeekBar      *m_seek;

    MediaButton  *m_btnPrev;
    MediaButton  *m_btnPlay;
    MediaButton  *m_btnNext;
    MediaButton  *m_btnVolDown;
    MediaButton  *m_btnVolUp;

    QLabel       *m_count;
    QListWidget  *m_list;
    QTimer       *m_refreshTimer;
    QTimer       *m_dotTimer;

    bool  m_hasTracks;
    bool  m_playing;
    qreal m_dotAngle;

    int   m_shownTrack;
    int   m_shownDuration;
    int   m_shownVolume;
    int   m_shownState;
    int   m_shownMode;

    /* 唱片上的绕转小圆点，只重绘这一小块 */
    QRect m_dotRect;
};

#endif /* AUDIO_H */
