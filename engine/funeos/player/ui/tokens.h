#pragma once
#ifdef FD_TOKENS_HEADER
#include FD_TOKENS_HEADER
#elif defined(FD_BOARD_R1) || defined(FD_BOARD_A30) || defined(FD_BOARD_A40) || defined(FD_BOARD_A50)
#include "tokens-r1.h"
#elif defined(FD_BOARD_V1)
#include "tokens-v1.h"
#elif defined(FD_BOARD_A105)
#include "tokens-a105.h"
#elif defined(FD_BOARD_PB)
#include "tokens-pb.h"
#elif defined(FD_BOARD_PBREC)
#include "tokens-pbrec.h"
#elif defined(FD_BOARD_DX160)
#include "tokens-dx160.h"
#else
#include <cstdint>

namespace fd::tok {

struct Token {
    const char* name;
    const char* value;
    const char* unit;
    int64_t num;
};

inline constexpr Token kTokens[] = {
    {"u", "1.5", "px_per_u", 98304},
    {"canvasW", "240", "u", 15728640},
    {"canvasH", "320", "u", 20971520},
    {"minTextPx", "12", "px", 786432},
    {"minStemPx", "0", "px", 0},
    {"textCoverGamma", "1.0", "ratio", 65536},
    {"fontHanEm", "0.958", "ratio", 62783},
    {"fontHanRise", "0.026", "em", 1704},
    {"fontHanMinPx", "0", "px", 0},
    {"formLand", "0", "count", 0},
    {"saverCjkEm", "0.80", "ratio", 52429},
    {"saverCjkRise", "0.028", "em", 1835},
    {"saverHalfRise", "0.037", "em", 2425},
    {"saverHangulEm", "0.74", "ratio", 48497},
    {"saverHangulRise", "0.103", "em", 6750},
    {"capHeight", "0.70", "em", 45875},
    {"xHeight", "0.476", "em", 31195},
    {"markClearPx", "1", "px", 65536},
    {"tracking", "-0.5", "u", -32768},
    {"trackingHeader", "-1.0", "u", -65536},
    {"type.hubHeader.size", "128", "u", 8388608},
    {"type.hubHeader.style", "Light", "style", 0},
    {"type.hubHeader.case", "lower", "case", 0},
    {"type.hubHeader.alpha", "0.4", "alpha", 26214},
    {"type.pageHeader.size", "150", "u", 9830400},
    {"type.pageHeader.style", "Light", "style", 0},
    {"type.pageHeader.case", "lower", "case", 0},
    {"type.pageHeader.alpha", "0.27", "alpha", 17695},
    {"type.albumHeader.size", "143", "u", 9371648},
    {"type.albumHeader.style", "Bold", "style", 0},
    {"type.albumHeader.case", "upper", "case", 0},
    {"type.albumHeader.alpha", "0.55", "alpha", 36045},
    {"type.homeItem.size", "34", "u", 2228224},
    {"type.homeItem.style", "SemiLight", "style", 0},
    {"type.homeItem.case", "lower", "case", 0},
    {"type.homeItem.alpha", "1.0", "alpha", 65536},
    {"type.homeItem.alphaDim", "0.6", "alpha", 39322},
    {"type.homeSubtitle.size", "8", "u", 524288},
    {"type.homeSubtitle.style", "Regular", "style", 0},
    {"type.homeSubtitle.case", "upper", "case", 0},
    {"type.homeSubtitle.alpha", "0.6", "alpha", 39322},
    {"type.quickplayHeader.size", "36.9", "u", 2418278},
    {"type.quickplayHeader.style", "Light", "style", 0},
    {"type.quickplayHeader.case", "mixed", "case", 0},
    {"type.quickplayHeader.alpha", "0.27", "alpha", 17695},
    {"type.quickplayHint.size", "11", "u", 720896},
    {"type.quickplayHint.style", "Bold", "style", 0},
    {"type.quickplayHint.case", "upper", "case", 0},
    {"type.quickplayHint.alpha", "1.0", "alpha", 65536},
    {"type.qpHint.size", "11.7", "u", 766771},
    {"type.qpHint.style", "Bold", "style", 0},
    {"type.qpHint.case", "upper", "case", 0},
    {"type.qpHint.alpha", "1.0", "alpha", 65536},
    {"type.pivotActive.size", "24.7", "u", 1618739},
    {"type.pivotActive.style", "Bold", "style", 0},
    {"type.pivotActive.case", "upper", "case", 0},
    {"type.pivotActive.alpha", "1.0", "alpha", 65536},
    {"type.pivotInactive.size", "24.7", "u", 1618739},
    {"type.pivotInactive.style", "Regular", "style", 0},
    {"type.pivotInactive.case", "upper", "case", 0},
    {"type.pivotInactive.alpha", "0.28", "alpha", 18350},
    {"type.sectionLabel.size", "8", "u", 524288},
    {"type.sectionLabel.style", "Regular", "style", 0},
    {"type.sectionLabel.case", "upper", "case", 0},
    {"type.sectionLabel.alpha", "0.6", "alpha", 39322},
    {"type.listPrimary.size", "14", "u", 917504},
    {"type.listPrimary.style", "Regular", "style", 0},
    {"type.listPrimary.case", "mixed", "case", 0},
    {"type.listPrimary.alpha", "1.0", "alpha", 65536},
    {"type.listPrimary.alphaDim", "0.85", "alpha", 55706},
    {"type.listPlaylist.size", "14", "u", 917504},
    {"type.listPlaylist.style", "Bold", "style", 0},
    {"type.listPlaylist.case", "upper", "case", 0},
    {"type.listPlaylist.alpha", "1.0", "alpha", 65536},
    {"type.listPlaylist.alphaDim", "0.85", "alpha", 55706},
    {"type.listSecondary.size", "11", "u", 720896},
    {"type.listSecondary.style", "Light", "style", 0},
    {"type.listSecondary.case", "mixed", "case", 0},
    {"type.listSecondary.alpha", "0.6", "alpha", 39322},
    {"type.listCount.size", "11", "u", 720896},
    {"type.listCount.style", "Light", "style", 0},
    {"type.listCount.case", "upper", "case", 0},
    {"type.listCount.alpha", "0.6", "alpha", 39322},
    {"type.listCollection.size", "15.7", "u", 1028915},
    {"type.listCollection.style", "Bold", "style", 0},
    {"type.listCollection.case", "upper", "case", 0},
    {"type.listCollection.alpha", "1.0", "alpha", 65536},
    {"type.listCollectionCount.size", "11", "u", 720896},
    {"type.listCollectionCount.style", "Regular", "style", 0},
    {"type.listCollectionCount.case", "upper", "case", 0},
    {"type.listCollectionCount.alpha", "0.6", "alpha", 39322},
    {"type.listLibSecondary.size", "11", "u", 720896},
    {"type.listLibSecondary.style", "Light", "style", 0},
    {"type.listLibSecondary.case", "mixed", "case", 0},
    {"type.listLibSecondary.alpha", "0.4", "alpha", 26214},
    {"type.listSong.size", "18.5", "u", 1212416},
    {"type.listSong.style", "Bold", "style", 0},
    {"type.listSong.case", "mixed", "case", 0},
    {"type.listSong.alpha", "1.0", "alpha", 65536},
    {"type.listSongSub.size", "12", "u", 786432},
    {"type.listSongSub.style", "Regular", "style", 0},
    {"type.listSongSub.case", "upper", "case", 0},
    {"type.listSongSub.alpha", "0.6", "alpha", 39322},
    {"type.detailName.size", "12.9", "u", 845414},
    {"type.detailName.style", "Bold", "style", 0},
    {"type.detailName.case", "upper", "case", 0},
    {"type.detailName.alpha", "1.0", "alpha", 65536},
    {"type.detailLabel.size", "13", "u", 851968},
    {"type.detailLabel.style", "Bold", "style", 0},
    {"type.detailLabel.case", "upper", "case", 0},
    {"type.detailLabel.alpha", "0.6", "alpha", 39322},
    {"type.detailTitle.size", "13", "u", 851968},
    {"type.detailTitle.style", "Bold", "style", 0},
    {"type.detailTitle.case", "upper", "case", 0},
    {"type.detailTitle.alpha", "1.0", "alpha", 65536},
    {"type.detailSub.size", "9", "u", 589824},
    {"type.detailSub.style", "Light", "style", 0},
    {"type.detailSub.case", "upper", "case", 0},
    {"type.detailSub.alpha", "0.6", "alpha", 39322},
    {"type.gridCaption.size", "9", "u", 589824},
    {"type.gridCaption.style", "Regular", "style", 0},
    {"type.gridCaption.case", "upper", "case", 0},
    {"type.gridCaption.alpha", "0.6", "alpha", 39322},
    {"type.gridCaption.alphaName", "0.6", "alpha", 39322},
    {"type.letterGlyph.size", "20", "u", 1310720},
    {"type.letterGlyph.style", "Regular", "style", 0},
    {"type.letterGlyph.case", "lower", "case", 0},
    {"type.letterGlyph.alpha", "1.0", "alpha", 65536},
    {"type.boxCaption.size", "14.8", "u", 969933},
    {"type.boxCaption.style", "Bold", "style", 0},
    {"type.boxCaption.case", "upper", "case", 0},
    {"type.boxCaption.alpha", "1.0", "alpha", 65536},
    {"type.boxCaptionLib.size", "14.8", "u", 969933},
    {"type.boxCaptionLib.style", "Regular", "style", 0},
    {"type.boxCaptionLib.case", "upper", "case", 0},
    {"type.boxCaptionLib.alpha", "1.0", "alpha", 65536},
    {"type.settingsItem.size", "17", "u", 1114112},
    {"type.settingsItem.style", "Bold", "style", 0},
    {"type.settingsItem.case", "upper", "case", 0},
    {"type.settingsItem.alpha", "1.0", "alpha", 65536},
    {"type.settingsItem.alphaDim", "0.6", "alpha", 39322},
    {"type.albcolTitle.size", "17", "u", 1114112},
    {"type.albcolTitle.style", "Bold", "style", 0},
    {"type.albcolTitle.case", "upper", "case", 0},
    {"type.albcolTitle.alpha", "1.0", "alpha", 65536},
    {"type.albcolArtist.size", "11", "u", 720896},
    {"type.albcolArtist.style", "Light", "style", 0},
    {"type.albcolArtist.case", "upper", "case", 0},
    {"type.albcolArtist.alpha", "0.4", "alpha", 26214},
    {"type.settingsValue.size", "11", "u", 720896},
    {"type.settingsValue.style", "Light", "style", 0},
    {"type.settingsValue.case", "upper", "case", 0},
    {"type.settingsValue.alpha", "0.6", "alpha", 39322},
    {"type.settingsSub.size", "11", "u", 720896},
    {"type.settingsSub.style", "Light", "style", 0},
    {"type.settingsSub.case", "mixed", "case", 0},
    {"type.settingsSub.alpha", "1.0", "alpha", 65536},
    {"type.settingsSub.alphaDim", "0.6", "alpha", 39322},
    {"type.npArtist.size", "20", "u", 1310720},
    {"type.npArtist.style", "Bold", "style", 0},
    {"type.npArtist.case", "upper", "case", 0},
    {"type.npArtist.alpha", "1.0", "alpha", 65536},
    {"type.npAlbum.size", "20", "u", 1310720},
    {"type.npAlbum.style", "Light", "style", 0},
    {"type.npAlbum.case", "upper", "case", 0},
    {"type.npAlbum.alpha", "0.85", "alpha", 55706},
    {"type.npTitle.size", "26", "u", 1703936},
    {"type.npTitle.style", "Light", "style", 0},
    {"type.npTitle.case", "mixed", "case", 0},
    {"type.npTitle.alpha", "1.0", "alpha", 65536},
    {"type.npNext.size", "13", "u", 851968},
    {"type.npNext.style", "Light", "style", 0},
    {"type.npNext.case", "mixed", "case", 0},
    {"type.npNext.alpha", "0.6", "alpha", 39322},
    {"type.npCount.size", "13", "u", 851968},
    {"type.npCount.style", "Light", "style", 0},
    {"type.npCount.case", "upper", "case", 0},
    {"type.npCount.alpha", "0.6", "alpha", 39322},
    {"type.time.size", "13", "u", 851968},
    {"type.time.style", "Regular", "style", 0},
    {"type.time.case", "mixed", "case", 0},
    {"type.time.alpha", "0.85", "alpha", 55706},
    {"type.npViewArtist.size", "20", "u", 1310720},
    {"type.npViewArtist.style", "Bold", "style", 0},
    {"type.npViewArtist.case", "upper", "case", 0},
    {"type.npViewArtist.alpha", "1.0", "alpha", 65536},
    {"type.npViewAlbum.size", "20", "u", 1310720},
    {"type.npViewAlbum.style", "Light", "style", 0},
    {"type.npViewAlbum.case", "upper", "case", 0},
    {"type.npViewAlbum.alpha", "0.85", "alpha", 55706},
    {"type.npViewTitle.size", "26", "u", 1703936},
    {"type.npViewTitle.style", "Light", "style", 0},
    {"type.npViewTitle.case", "mixed", "case", 0},
    {"type.npViewTitle.alpha", "1.0", "alpha", 65536},
    {"type.npViewNext.size", "13", "u", 851968},
    {"type.npViewNext.style", "Light", "style", 0},
    {"type.npViewNext.case", "mixed", "case", 0},
    {"type.npViewNext.alpha", "0.6", "alpha", 39322},
    {"type.npViewTime.size", "13", "u", 851968},
    {"type.npViewTime.style", "Regular", "style", 0},
    {"type.npViewTime.case", "mixed", "case", 0},
    {"type.npViewTime.alpha", "0.85", "alpha", 55706},
    {"type.overlayNumber.size", "48", "u", 3145728},
    {"type.overlayNumber.style", "Light", "style", 0},
    {"type.overlayNumber.alpha", "0.6", "alpha", 39322},
    {"type.overlayLabel.size", "7", "u", 458752},
    {"type.overlayLabel.style", "Bold", "style", 0},
    {"type.overlayLabel.case", "upper", "case", 0},
    {"type.overlayLabel.alpha", "0.6", "alpha", 39322},
    {"type.jumpExit.size", "11", "u", 720896},
    {"type.jumpExit.style", "Bold", "style", 0},
    {"type.jumpExit.case", "upper", "case", 0},
    {"type.jumpExit.alpha", "0.6", "alpha", 39322},
    {"type.jumpCell.size", "26.2", "u", 1717043},
    {"type.jumpCell.style", "Bold", "style", 0},
    {"type.jumpCell.case", "lower", "case", 0},
    {"type.jumpCell.alpha", "1.0", "alpha", 65536},
    {"type.toastArtist.size", "10", "u", 655360},
    {"type.toastArtist.style", "Bold", "style", 0},
    {"type.toastArtist.case", "upper", "case", 0},
    {"type.toastArtist.alpha", "1.0", "alpha", 65536},
    {"type.toastTitle.size", "14", "u", 917504},
    {"type.toastTitle.style", "Light", "style", 0},
    {"type.toastTitle.case", "mixed", "case", 0},
    {"type.toastTitle.alpha", "1.0", "alpha", 65536},
    {"type.toastLine.size", "14.85", "u", 973210},
    {"type.toastLine.style", "Light", "style", 0},
    {"type.toastLine.case", "mixed", "case", 0},
    {"type.toastLine.alpha", "1.0", "alpha", 65536},
    {"type.volArtist.size", "14.5", "u", 950272},
    {"type.volArtist.style", "Bold", "style", 0},
    {"type.volArtist.case", "upper", "case", 0},
    {"type.volArtist.alpha", "1.0", "alpha", 65536},
    {"type.volTitle.size", "21.4", "u", 1402470},
    {"type.volTitle.style", "Regular", "style", 0},
    {"type.volTitle.case", "mixed", "case", 0},
    {"type.volTitle.alpha", "1.0", "alpha", 65536},
    {"type.volSeek.size", "20.6", "u", 1350042},
    {"type.volSeek.style", "Bold", "style", 0},
    {"type.volSeek.case", "mixed", "case", 0},
    {"type.volSeek.alpha", "1.0", "alpha", 65536},
    {"type.saverClock.size", "50", "u", 3276800},
    {"type.saverClock.style", "Light", "style", 0},
    {"type.saverClock.alpha", "1.0", "alpha", 65536},
    {"type.saverFourth.size", "88.0", "u", 5767168},
    {"type.saverFourth.style", "SemiLight", "style", 0},
    {"type.saverFourth.case", "upper", "case", 0},
    {"type.saverFourth.alpha", "1.0", "alpha", 65536},
    {"type.lockTitle.size", "32", "u", 2097152},
    {"type.lockTitle.style", "Light", "style", 0},
    {"type.lockTitle.alpha", "1.0", "alpha", 65536},
    {"type.lockArtist.size", "20", "u", 1310720},
    {"type.lockArtist.style", "Light", "style", 0},
    {"type.lockArtist.alpha", "0.85", "alpha", 55706},
    {"type.lockAlbum.size", "16", "u", 1048576},
    {"type.lockAlbum.style", "Light", "style", 0},
    {"type.lockAlbum.alpha", "0.6", "alpha", 39322},
    {"type.dialogTitle.size", "22", "u", 1441792},
    {"type.dialogTitle.style", "Light", "style", 0},
    {"type.dialogTitle.case", "lower", "case", 0},
    {"type.dialogTitle.alpha", "1.0", "alpha", 65536},
    {"type.dialogItem.size", "17", "u", 1114112},
    {"type.dialogItem.style", "Bold", "style", 0},
    {"type.dialogItem.case", "upper", "case", 0},
    {"type.dialogItem.alpha", "1.0", "alpha", 65536},
    {"type.dialogItem.alphaDim", "0.6", "alpha", 39322},
    {"type.watermark.size", "14", "u", 917504},
    {"type.watermark.style", "Light", "style", 0},
    {"type.watermark.case", "mixed", "case", 0},
    {"type.watermark.alpha", "0.08", "alpha", 5243},
    {"color.bg", "#111111", "rgb", 0x111111},
    {"key.layer", "#111111", "rgb", 0x111111},
    {"color.bgElevated", "#181818", "rgb", 0x181818},
    {"color.tile", "#202020", "rgb", 0x202020},
    {"color.tilePressed", "#2A2A2A", "rgb", 0x2A2A2A},
    {"color.border", "#2C2C2C", "rgb", 0x2C2C2C},
    {"color.pageHeader", "#FFFFFF", "rgb", 0xFFFFFF},
    {"color.pivotInactive", "#FFFFFF", "rgb", 0xFFFFFF},
    {"alpha.full", "1.0", "alpha", 65536},
    {"alpha.high", "0.85", "alpha", 55706},
    {"alpha.mid", "0.6", "alpha", 39322},
    {"alpha.low", "0.4", "alpha", 26214},
    {"alpha.faint", "0.08", "alpha", 5243},
    {"scrim.sheet.alpha", "0.55", "alpha", 36045},
    {"scrim.overlay.alpha", "0.8", "alpha", 52429},
    {"color.black", "#000000", "rgb", 0x000000},
    {"dim.alpha", "0.6", "alpha", 39322},
    {"backdrop.stop0.pos", "0.0", "ratio", 0},
    {"backdrop.stop0.alpha", "0.15", "alpha", 9830},
    {"backdrop.stop1.pos", "0.55", "ratio", 36045},
    {"backdrop.stop1.alpha", "0.35", "alpha", 22938},
    {"backdrop.stop2.pos", "1.0", "ratio", 65536},
    {"backdrop.stop2.alpha", "0.75", "alpha", 49152},
    {"pageSurface.alphaTop", "0.15", "alpha", 9830},
    {"accent.hueDefault", "350", "deg", 22937600},
    {"accent.hueStep", "10", "deg", 655360},
    {"accent.hueCount", "36", "count", 2359296},
    {"accent.value", "0.98", "ratio", 64225},
    {"accent.satMax", "83", "pct", 5439488},
    {"accent.satMin", "40", "pct", 2621440},
    {"accent.lumFloor", "0.149", "ratio", 9765},
    {"accent.brightSat", "0.84", "ratio", 55050},
    {"accent.default", "#FA2A4D", "rgb", 0xFA2A4D},
    {"accent.brightDefault", "#FF4D6B", "rgb", 0xFF4D6B},
    {"accent.h0", "#FA2A2A", "rgb", 0xFA2A2A},
    {"accent.h10", "#FA4D2A", "rgb", 0xFA4D2A},
    {"accent.h20", "#FA702A", "rgb", 0xFA702A},
    {"accent.h30", "#FA922A", "rgb", 0xFA922A},
    {"accent.h40", "#FAB52A", "rgb", 0xFAB52A},
    {"accent.h50", "#FAD72A", "rgb", 0xFAD72A},
    {"accent.h60", "#FAFA2A", "rgb", 0xFAFA2A},
    {"accent.h70", "#D7FA2A", "rgb", 0xD7FA2A},
    {"accent.h80", "#B5FA2A", "rgb", 0xB5FA2A},
    {"accent.h90", "#92FA2A", "rgb", 0x92FA2A},
    {"accent.h100", "#70FA2A", "rgb", 0x70FA2A},
    {"accent.h110", "#4DFA2A", "rgb", 0x4DFA2A},
    {"accent.h120", "#2AFA2A", "rgb", 0x2AFA2A},
    {"accent.h130", "#2AFA4D", "rgb", 0x2AFA4D},
    {"accent.h140", "#2AFA70", "rgb", 0x2AFA70},
    {"accent.h150", "#2AFA92", "rgb", 0x2AFA92},
    {"accent.h160", "#2AFAB5", "rgb", 0x2AFAB5},
    {"accent.h170", "#2AFAD7", "rgb", 0x2AFAD7},
    {"accent.h180", "#2AFAFA", "rgb", 0x2AFAFA},
    {"accent.h190", "#2AD7FA", "rgb", 0x2AD7FA},
    {"accent.h200", "#2AB5FA", "rgb", 0x2AB5FA},
    {"accent.h210", "#2A92FA", "rgb", 0x2A92FA},
    {"accent.h220", "#2A70FA", "rgb", 0x2A70FA},
    {"accent.h230", "#395AFA", "rgb", 0x395AFA},
    {"accent.h240", "#5555FA", "rgb", 0x5555FA},
    {"accent.h250", "#6A4DFA", "rgb", 0x6A4DFA},
    {"accent.h260", "#7F41FA", "rgb", 0x7F41FA},
    {"accent.h270", "#932DFA", "rgb", 0x932DFA},
    {"accent.h280", "#B52AFA", "rgb", 0xB52AFA},
    {"accent.h290", "#D72AFA", "rgb", 0xD72AFA},
    {"accent.h300", "#FA2AFA", "rgb", 0xFA2AFA},
    {"accent.h310", "#FA2AD7", "rgb", 0xFA2AD7},
    {"accent.h320", "#FA2AB5", "rgb", 0xFA2AB5},
    {"accent.h330", "#FA2A92", "rgb", 0xFA2A92},
    {"accent.h340", "#FA2A70", "rgb", 0xFA2A70},
    {"accent.h350", "#FA2A4D", "rgb", 0xFA2A4D},
    {"color.ink", "#FFFFFF", "rgb", 0xFFFFFF},
    {"light.bg", "#FFFFFF", "rgb", 0xFFFFFF},
    {"light.bgElevated", "#F6F6F6", "rgb", 0xF6F6F6},
    {"light.tile", "#EEEEEE", "rgb", 0xEEEEEE},
    {"light.tilePressed", "#D8D8D9", "rgb", 0xD8D8D9},
    {"light.border", "#C4C4C5", "rgb", 0xC4C4C5},
    {"light.pageHeader", "#373A3D", "rgb", 0x373A3D},
    {"light.pivotInactive", "#373A3D", "rgb", 0x373A3D},
    {"light.ink", "#373A3D", "rgb", 0x373A3D},
    {"accent.light.lumMax", "0.243", "ratio", 15925},
    {"accent.light.default", "#FA2A4D", "rgb", 0xFA2A4D},
    {"accent.light.brightDefault", "#F04964", "rgb", 0xF04964},
    {"accent.light.h0", "#FA2A2A", "rgb", 0xFA2A2A},
    {"accent.light.h10", "#F24B29", "rgb", 0xF24B29},
    {"accent.light.h20", "#DB6225", "rgb", 0xDB6225},
    {"accent.light.h30", "#C47321", "rgb", 0xC47321},
    {"accent.light.h40", "#AD7D1D", "rgb", 0xAD7D1D},
    {"accent.light.h50", "#9C861A", "rgb", 0x9C861A},
    {"accent.light.h60", "#8A8A17", "rgb", 0x8A8A17},
    {"accent.light.h70", "#7B8F18", "rgb", 0x7B8F18},
    {"accent.light.h80", "#699119", "rgb", 0x699119},
    {"accent.light.h90", "#58961A", "rgb", 0x58961A},
    {"accent.light.h100", "#44991A", "rgb", 0x44991A},
    {"accent.light.h110", "#2F991A", "rgb", 0x2F991A},
    {"accent.light.h120", "#1A9C1A", "rgb", 0x1A9C1A},
    {"accent.light.h130", "#1A9C30", "rgb", 0x1A9C30},
    {"accent.light.h140", "#1A9944", "rgb", 0x1A9944},
    {"accent.light.h150", "#1A995A", "rgb", 0x1A995A},
    {"accent.light.h160", "#1A996F", "rgb", 0x1A996F},
    {"accent.light.h170", "#1A9682", "rgb", 0x1A9682},
    {"accent.light.h180", "#1A9696", "rgb", 0x1A9696},
    {"accent.light.h190", "#1D93AB", "rgb", 0x1D93AB},
    {"accent.light.h200", "#218EC4", "rgb", 0x218EC4},
    {"accent.light.h210", "#2788E8", "rgb", 0x2788E8},
    {"accent.light.h220", "#2A70FA", "rgb", 0x2A70FA},
    {"accent.light.h230", "#395AFA", "rgb", 0x395AFA},
    {"accent.light.h240", "#5555FA", "rgb", 0x5555FA},
    {"accent.light.h250", "#6A4DFA", "rgb", 0x6A4DFA},
    {"accent.light.h260", "#7F41FA", "rgb", 0x7F41FA},
    {"accent.light.h270", "#932DFA", "rgb", 0x932DFA},
    {"accent.light.h280", "#B52AFA", "rgb", 0xB52AFA},
    {"accent.light.h290", "#D72AFA", "rgb", 0xD72AFA},
    {"accent.light.h300", "#E627E6", "rgb", 0xE627E6},
    {"accent.light.h310", "#ED28CC", "rgb", 0xED28CC},
    {"accent.light.h320", "#F52AB1", "rgb", 0xF52AB1},
    {"accent.light.h330", "#FA2A92", "rgb", 0xFA2A92},
    {"accent.light.h340", "#FA2A70", "rgb", 0xFA2A70},
    {"accent.light.h350", "#FA2A4D", "rgb", 0xFA2A4D},
    {"focus.border", "2", "u", 131072},
    {"scrollbar.width", "4", "u", 262144},
    {"scrollbar.x", "236", "u", 15466496},
    {"scrollbar.min", "25", "u", 1638400},
    {"scrollbar.alpha", "0.2", "alpha", 13107},
    {"scrollbar.hold", "1500", "ms", 98304000},
    {"scrollbar.fade", "500", "ms", 32768000},
    {"edge", "16", "u", 1048576},
    {"hubEdge", "20", "u", 1310720},
    {"homeTextX", "70", "u", 4587520},
    {"homePitch", "55", "u", 3604480},
    {"homeFirstBaseline", "48", "u", 3145728},
    {"homeSubtitleX", "10", "u", 655360},
    {"homeSubtitleDrop", "8", "u", 524288},
    {"homeSubtitleTailDrop", "8", "u", 524288},
    {"homeWatermarkBaseline", "304", "u", 19922944},
    {"qpPeekScale", "0.30", "ratio", 19661},
    {"qpPeekX", "0", "u", 0},
    {"qpPeekY", "130", "u", 8519680},
    {"qpPeekAlpha", "0.4", "alpha", 26214},
    {"headerBand", "70", "u", 4587520},
    {"headerXHeightBottom", "66", "u", 4325376},
    {"pivotTop", "58", "u", 3801088},
    {"pivotBottom", "86", "u", 5636096},
    {"pivotBaseline", "79", "u", 5177344},
    {"pivotGap", "6.6", "u", 432538},
    {"pivotActiveGap", "7.7", "u", 504627},
    {"pivotLeadGap", "22", "u", 1441792},
    {"contentTop", "98", "u", 6422528},
    {"page.headerX", "-22", "u", -1441792},
    {"page.headerBaseline", "52", "u", 3407872},
    {"page.pivotBaseline", "79", "u", 5177344},
    {"page.contentTop", "98", "u", 6422528},
    {"page.listClipDrop", "15.8", "u", 1035469},
    {"page.countBaseline", "79", "u", 5177344},
    {"page.albumHeaderX", "-28", "u", -1835008},
    {"page.settingsHeaderX", "-17.3", "u", -1133773},
    {"page.settingsHeaderAlpha", "0.64", "alpha", 41943},
    {"page.rowTitle", "19", "u", 1245184},
    {"tileS", "53", "u", 3473408},
    {"gridTile", "65", "u", 4259840},
    {"gridX", "7", "u", 458752},
    {"gridGap", "15.5", "u", 1015808},
    {"gutter", "12", "u", 786432},
    {"gridCols", "3", "count", 196608},
    {"tileCaptionDrop", "11", "u", 720896},
    {"tileCaptionPitch", "11", "u", 720896},
    {"tileCaptionBand", "24", "u", 1572864},
    {"tileCellH", "89", "u", 5832704},
    {"tileRowPitch", "101", "u", 6619136},
    {"tileL", "116", "u", 7602176},
    {"tileLGutter", "8", "u", 524288},
    {"letterTileBorder", "1", "u", 65536},
    {"letterTileBorderAlpha", "0.4", "alpha", 26214},
    {"letterTileBorderFocused", "2", "u", 131072},
    {"boxLine", "1", "u", 65536},
    {"boxLineAlpha", "0.4", "alpha", 26214},
    {"boxInset", "1.7", "u", 111411},
    {"boxCaptionPitch", "12.1", "u", 792986},
    {"boxCaptionX", "3.75", "u", 245760},
    {"boxCaptionBase", "4.4", "u", 288358},
    {"boxLines", "3", "count", 196608},
    {"boxLinesPlaying", "2", "count", 131072},
    {"letterInsetX", "6", "u", 393216},
    {"letterInsetBaseline", "8", "u", 524288},
    {"rowHeight", "40", "u", 2621440},
    {"rowTextInset", "4", "u", 262144},
    {"rowCollection", "55", "u", 3604480},
    {"rowPlayRing", "29", "u", 1900544},
    {"rowPlayRingX", "34.5", "u", 2260992},
    {"rowCollectionTextX", "55.2", "u", 3617587},
    {"rowThumb", "12.6", "u", 825754},
    {"rowThumbGap", "4", "u", 262144},
    {"rowThumbDrop", "5.9", "u", 386662},
    {"rowThumbIndent", "4.8", "u", 314573},
    {"rowCountDrop", "2.6", "u", 170394},
    {"dividerTileCollection", "46", "u", 3014656},
    {"dividerTile", "36", "u", 2359296},
    {"rowRing", "20", "u", 1310720},
    {"songIndent", "24", "u", 1572864},
    {"songSubDrop", "14.5", "u", 950272},
    {"rowSong", "53.2", "u", 3486515},
    {"detailRow", "124", "u", 8126464},
    {"detailNameDrop", "15", "u", 983040},
    {"detailNameBaseline", "90", "u", 5898240},
    {"detailRingTop", "112", "u", 7340032},
    {"detailRing", "32", "u", 2097152},
    {"detailRingGap", "25", "u", 1638400},
    {"detailRingCount", "3", "count", 196608},
    {"detailRingInset", "8", "u", 524288},
    {"detailLabelDrop", "12", "u", 786432},
    {"detailLabelBaseline", "189", "u", 12386304},
    {"detailRowsTop", "196", "u", 12845056},
    {"detailTextX", "144", "u", 9437184},
    {"detailTitleDrop", "28", "u", 1835008},
    {"detailTitlePitch", "15", "u", 983040},
    {"detailTitleLines", "2", "count", 131072},
    {"detailSubPitch", "13", "u", 851968},
    {"detailRingX0", "20", "u", 1310720},
    {"detailRingX1", "95", "u", 6225920},
    {"detailRingX2", "170", "u", 11141120},
    {"detailBlockRing", "50", "u", 3276800},
    {"albumArtX", "16", "u", 1048576},
    {"albumArtTop", "124", "u", 8126464},
    {"albcolTop", "99.5", "u", 6520832},
    {"albcolPitch", "119.5", "u", 7831552},
    {"albcolRing", "33", "u", 2162688},
    {"albcolRingInset", "20.7", "u", 1356595},
    {"albcolRingDrop", "22.5", "u", 1474560},
    {"albcolTextGap", "6", "u", 393216},
    {"albcolTitleTop", "26.9", "u", 1762918},
    {"albcolTitlePitch", "19.6", "u", 1284506},
    {"albcolTitleLines", "2", "count", 131072},
    {"albcolArtistPitch", "15", "u", 983040},
    {"albcolTrackDrop", "10", "u", 655360},
    {"albcolTrackPitch", "10", "u", 655360},
    {"albcolTrackTail", "0", "count", 0},
    {"albcolLetter", "61", "u", 3997696},
    {"albumRowsGap", "12", "u", 786432},
    {"albumRowsTop", "252", "u", 16515072},
    {"albumRingCx0", "29.7", "u", 1946419},
    {"albumRingCx1", "118.5", "u", 7766016},
    {"albumRingCx2", "207.5", "u", 13598720},
    {"albumRingFade", "63", "u", 4128768},
    {"settingsPitch", "43", "u", 2818048},
    {"settingsLabelBaselineInset", "8", "u", 524288},
    {"settingsSwatch", "12", "u", 786432},
    {"settingsSwatchGap", "4", "u", 262144},
    {"settingsTitlePitch", "17", "u", 1114112},
    {"settingsSubPad", "0.3259", "ratio", 21358},
    {"settingsValueFocused", "0.85", "alpha", 55706},
    {"settingsValueDim", "0.4", "alpha", 26214},
    {"eqValueGap", "8", "u", 524288},
    {"queueCountBaseline", "79", "u", 5177344},
    {"queueRowsTop", "98", "u", 6422528},
    {"backRing", "64", "u", 4194304},
    {"backRingStroke", "4", "u", 262144},
    {"backRingX", "-6", "u", -393216},
    {"backRingY", "-15", "u", -983040},
    {"npBackRing", "64", "u", 4194304},
    {"npBackRingStroke", "4", "u", 262144},
    {"npBackRingX", "-6", "u", -393216},
    {"npBackRingY", "-15", "u", -983040},
    {"npBackGlyph", "32", "u", 2097152},
    {"touchSlop", "25", "u", 1638400},
    {"flingCap", "4500", "u_per_s", 294912000},
    {"flingStop", "1", "u_per_s", 65536},
    {"flingMin", "50", "u_per_s", 3276800},
    {"npTextTop", "86", "u", 5636096},
    {"npAlbumBaseline", "110", "u", 7208960},
    {"npArtistY", "86", "u", 5636096},
    {"npAlbumY", "110", "u", 7208960},
    {"npFromBaseline", "66", "u", 4325376},
    {"npArtTop", "124", "u", 8126464},
    {"npArt", "76", "u", 4980736},
    {"npProgressY", "200", "u", 13107200},
    {"npProgressThick", "2", "u", 131072},
    {"npTimeDrop", "14", "u", 917504},
    {"npBarHeight", "2", "u", 131072},
    {"npBarGap", "0.88", "u", 57672},
    {"npBarTrack", "0.15", "alpha", 9830},
    {"npTimeBaseline", "14", "u", 917504},
    {"npTitleY", "238", "u", 15597568},
    {"npTextX", "16", "u", 1048576},
    {"npArtX", "16", "u", 1048576},
    {"npTextRight", "224", "u", 14680064},
    {"npNextIndent", "40", "u", 2621440},
    {"npNextPitch", "18", "u", 1179648},
    {"npNextDrop", "18", "u", 1179648},
    {"npNextLinePitch", "18", "u", 1179648},
    {"npNextCount", "1", "count", 65536},
    {"npNextNavCount", "1", "count", 65536},
    {"npRing", "32", "u", 2097152},
    {"npRingStroke", "3", "u", 196608},
    {"npRepeatOne", "24", "u", 1572864},
    {"npRepeatOneR", "16.7", "u", 1094451},
    {"npRepeatOneAt", "317", "deg", 20774912},
    {"npRepeatOneSweep", "270", "deg", 17694720},
    {"npRingY", "280", "u", 18350080},
    {"npRingNavY", "280", "u", 18350080},
    {"npRingX0", "31.2", "u", 2044723},
    {"npRingX1", "120", "u", 7864320},
    {"npRingX2", "208.8", "u", 13683917},
    {"npRingCx0", "31.2", "u", 2044723},
    {"npRingCx1", "120", "u", 7864320},
    {"npRingCx2", "208.8", "u", 13683917},
    {"npBtGlyph", "64", "u", 4194304},
    {"seekStepMs", "10000", "ms", 655360000},
    {"seekHoldMs", "400", "ms", 26214400},
    {"seekTickMs", "250", "ms", 16384000},
    {"seekTickStepMs", "1000", "ms", 65536000},
    {"seekEndMarginMs", "1000", "ms", 65536000},
    {"seekRampMs", "48", "ms", 3145728},
    {"seekStageMs", "710", "ms", 46530560},
    {"seekStepMaxMs", "4000", "ms", 262144000},
    {"seekRunInMs", "2000", "ms", 131072000},
    {"seekReadoutHold", "960", "ms", 62914560},
    {"seekNumberJoin", "0.53", "ratio", 34734},
    {"statusHeight", "12", "u", 786432},
    {"statusTop", "10", "u", 655360},
    {"statusGap", "8", "u", 524288},
    {"npStatusHeight", "12", "u", 786432},
    {"npStatusTop", "10", "u", 655360},
    {"npStatusRight", "16", "u", 1048576},
    {"npStatusGap", "8", "u", 524288},
    {"npStatusText", "13", "u", 851968},
    {"npStatusBatteryW", "0", "u", 0},
    {"npStatusBatteryH", "0", "u", 0},
    {"npStatusBatteryNub", "0", "u", 0},
    {"npStatusBatteryNubH", "0", "u", 0},
    {"statusBatteryX", "6", "box", 393216},
    {"statusBatteryY", "12", "box", 786432},
    {"statusBatteryW", "16", "box", 1048576},
    {"statusBatteryH", "8", "box", 524288},
    {"saverArt", "56", "u", 3670016},
    {"saverBottomMargin", "24", "u", 1572864},
    {"saverFourthBaseline", "324.0", "u", 21233664},
    {"saverAlbumPitch", "16", "u", 1048576},
    {"saverClockBaseline", "51", "u", 3342336},
    {"lockArt", "56", "u", 3670016},
    {"lockBtGlyph", "46.66667", "u", 3058347},
    {"lockArtY", "240", "u", 15728640},
    {"lockTextX", "80", "u", 5242880},
    {"lockTitleDrop", "22.4", "u", 1468006},
    {"lockArtistPitch", "20", "u", 1310720},
    {"lockAlbumPitch", "16", "u", 1048576},
    {"overlayRing", "64", "u", 4194304},
    {"overlayGlyph", "20", "u", 1310720},
    {"overlayGlyphOffset", "80", "u", 5242880},
    {"toastHeight", "40", "u", 2621440},
    {"toastArtistBaseline", "16", "u", 1048576},
    {"toastTitleBaseline", "34", "u", 2228224},
    {"toastLineHeight", "36.3", "u", 2378957},
    {"toastLineBaseline", "20.8", "u", 1363149},
    {"toastLineX", "7.10", "u", 465306},
    {"toastLineEnd", "7.9", "u", 517734},
    {"jumpCols", "4", "count", 262144},
    {"jumpGap", "4.24", "u", 277873},
    {"jumpLeft", "10.01", "u", 656015},
    {"jumpPitch", "56.03", "u", 3671982},
    {"jumpCells", "38", "count", 2490368},
    {"jumpTop", "19.54", "u", 1280573},
    {"jumpExitCx", "23.3", "u", 1526989},
    {"jumpExitTop", "21.1", "u", 1382810},
    {"jumpLetterInsetX", "2.78", "u", 182190},
    {"jumpLetterInsetBaseline", "4.01", "u", 262799},
    {"jumpSearchGlyph", "17", "u", 1114112},
    {"jumpSearchH", "27.43", "u", 1797652},
    {"searchBoxH", "29.8", "u", 1952973},
    {"searchBoxGap", "15.6", "u", 1022362},
    {"searchBoxInset", "5.7", "u", 373555},
    {"searchBoxDescentGap", "1", "u", 65536},
    {"searchBoxBorder", "1", "u", 65536},
    {"searchBoxBorderAlpha", "0.19", "alpha", 12452},
    {"searchBoxFillAlpha", "0.1", "alpha", 6554},
    {"kb.fieldTop", "16", "u", 1048576},
    {"kb.fieldH", "37", "u", 2424832},
    {"kb.fieldText", "24.3", "u", 1592525},
    {"kb.cursorW", "2", "u", 131072},
    {"kb.keyW", "50.5", "u", 3309568},
    {"kb.keyH", "59.25", "u", 3883008},
    {"kb.top", "61", "u", 3997696},
    {"kb.toggleLandW", "51", "u", 3342336},
    {"kb.coverHalf", "27", "u", 1769472},
    {"kb.qPanelH", "169.5", "u", 11108352},
    {"glyphBox", "32", "u", 2097152},
    {"glyphStroke", "4", "u", 262144},
    {"ringStrokeFocused", "4", "u", 262144},
    {"ringStrokeIdle", "3", "u", 196608},
    {"ringArcStart", "-90", "deg", -5898240},
    {"overlayPlusY", "72", "u", 4718592},
    {"overlayAnchorH", "480", "u", 31457280},
    {"overlayAnchorScale", "0.6667", "ratio", 43693},
    {"overlayRingY", "144", "u", 9437184},
    {"overlayMinusY", "248", "u", 16252928},
    {"overlayLabelDrop", "8", "u", 524288},
    {"overlayBottomMargin", "24", "u", 1572864},
    {"overlayTextPitch", "18", "u", 1179648},
    {"overlayTitleBottom", "296", "u", 19398656},
    {"overlayLit", "1.0", "alpha", 65536},
    {"overlayDim", "0.4", "alpha", 26214},
    {"vol.ring", "76.8", "u", 5033165},
    {"vol.ringStroke", "5.3", "u", 347341},
    {"vol.hit", "64", "u", 4194304},
    {"vol.plus", "41.2", "u", 2700083},
    {"vol.minus", "43.47", "u", 2848850},
    {"vol.pause", "41.6", "u", 2726298},
    {"vol.playScale", "1.2", "ratio", 78643},
    {"vol.skip", "46", "u", 3014656},
    {"vol.skipX", "88.2", "u", 5780275},
    {"vol.pauseGap", "9.3", "u", 609485},
    {"vol.glowSkip", "4", "u", 262144},
    {"vol.glowRing", "3.1", "u", 203162},
    {"pressGlowDilate", "1.32", "u", 86508},
    {"pressGlow", "1.76", "u", 115343},
    {"pressGlowAlpha", "0.75", "alpha", 49152},
    {"homeGlowDilate", "1.67", "u", 109445},
    {"homeGlow", "2.67", "u", 174981},
    {"homeGlowAlpha", "0.65", "alpha", 42598},
    {"tileGlowDilate", "5", "u", 327680},
    {"tileGlow", "6", "u", 393216},
    {"tileGlowAlpha", "0.9", "alpha", 58982},
    {"vol.discAlpha", "0.47", "ratio", 30802},
    {"vol.number", "76", "u", 4980736},
    {"vol.label", "9.0", "u", 589824},
    {"vol.labelY", "271.2", "u", 17773363},
    {"vol.exit", "12.4", "u", 812646},
    {"vol.plusY", "56.5", "u", 3702784},
    {"vol.numberY", "64.6", "u", 4233626},
    {"vol.numberX", "11.9", "u", 779878},
    {"vol.numberClear", "3.5", "u", 229376},
    {"vol.ringY", "159.4", "u", 10446438},
    {"vol.minusY", "263.6", "u", 17275290},
    {"vol.slideStride", "51.6129", "u", 3382503},
    {"vol.tilt", "14", "deg", 917504},
    {"vol.tiltReach", "88", "u", 5767168},
    {"vol.exitX", "25.2", "u", 1651507},
    {"vol.exitY", "6.6", "u", 432538},
    {"vol.textX", "6.4", "u", 419430},
    {"vol.textY", "290.8", "u", 19057869},
    {"vol.textGap", "16.45", "u", 1078067},
    {"vol.textPitch", "18.6", "u", 1218970},
    {"vol.textClip", "0.8", "u", 52429},
    {"vol.textClear", "3.5", "u", 229376},
    {"vol.seekX", "8.9", "u", 583270},
    {"vol.seekRight", "9.9", "u", 648806},
    {"vol.seekDrop", "3.1", "u", 203162},
    {"batteryLowPercent", "10", "pct", 655360},
    {"qpEdge", "33.7", "u", 2208563},
    {"qpTile", "74.1", "u", 4856218},
    {"qpGutter", "2", "u", 131072},
    {"qpW", "183.9", "u", 12052070},
    {"qpFirstBaseline", "35", "u", 2293760},
    {"qpContentDrop", "5", "u", 327680},
    {"qpSectionGap", "67.5", "u", 4423680},
    {"qpHintDrop", "16", "u", 1048576},
    {"qpHintPitch", "11", "u", 720896},
    {"qpHintW", "138", "u", 9043968},
    {"qpTilePad", "5", "u", 327680},
    {"qpTextX", "30.0", "u", 1966080},
    {"qpBaseline", "98.9", "u", 6481510},
    {"qpTileTop", "4.9", "u", 321126},
    {"qpHintBase", "11.8", "u", 773325},
    {"qpHintStep", "10.0", "u", 655360},
    {"qpHintGap", "71.4", "u", 4679270},
    {"qpEndPad", "68.8", "u", 4508877},
    {"qpPlayTop", "2.4", "u", 157286},
    {"qpPlayGap", "52.4", "u", 3434086},
    {"homeBarX", "62", "u", 4063232},
    {"homeBarTop", "23.8", "u", 1559757},
    {"homeBarH", "37.4", "u", 2451046},
    {"focusBandBottom", "280", "u", 18350080},
    {"motion.perspective", "552", "u", 36175872},
    {"motion.homeEnter", "220", "ms", 14417920},
    {"motion.homeEnterPeek", "420", "ms", 27525120},
    {"motion.homeEnterStagger", "20", "ms", 1310720},
    {"motion.homeEnterShift", "24", "u", 1572864},
    {"motion.swap", "167", "ms", 10944512},
    {"motion.leave", "133", "ms", 8716288},
    {"motion.headerZoom", "1.34", "ratio", 87818},
    {"motion.headerZoomX", "92.4", "u", 6055526},
    {"motion.headerZoomY", "191.6", "u", 12556698},
    {"motion.headerDelay", "138", "ms", 9043968},
    {"motion.header", "135", "ms", 8847360},
    {"motion.pivotInX", "49.8", "u", 3263693},
    {"motion.pivotInY", "28.2", "u", 1848115},
    {"motion.pivotDelay", "167", "ms", 10944512},
    {"motion.pivotIn", "167", "ms", 10944512},
    {"motion.pivotFade", "67", "ms", 4390912},
    {"motion.groundDelay", "167", "ms", 10944512},
    {"motion.ground", "133", "ms", 8716288},
    {"motion.contentScale", "0.71", "ratio", 46531},
    {"motion.contentX", "0.5", "ratio", 32768},
    {"motion.contentY", "0.4875", "ratio", 31949},
    {"motion.contentDelay", "434", "ms", 28442624},
    {"motion.content", "200", "ms", 13107200},
    {"motion.t2Swap", "300", "ms", 19660800},
    {"motion.t2Word", "435", "ms", 28508160},
    {"motion.t2BaseDelay", "0", "ms", 0},
    {"motion.t2Base", "435", "ms", 28508160},
    {"motion.t2Peek", "200", "ms", 13107200},
    {"motion.t2PivotX", "189", "u", 12386304},
    {"motion.t2PivotY", "157.3", "u", 10308813},
    {"motion.t2GroundDelay", "300", "ms", 19660800},
    {"motion.t2Ground", "67", "ms", 4390912},
    {"motion.t2ContentDelay", "595", "ms", 38993920},
    {"motion.t2Content", "460", "ms", 30146560},
    {"motion.t2FadeDelay", "634", "ms", 41549824},
    {"motion.t2Fade", "100", "ms", 6553600},
    {"motion.t4hSwap", "300", "ms", 19660800},
    {"motion.t4hPivot", "67", "ms", 4390912},
    {"motion.t4hContent", "167", "ms", 10944512},
    {"motion.t4hItems", "33", "ms", 2162688},
    {"motion.t4hSubDelay", "326", "ms", 21364736},
    {"motion.t4hSub", "220", "ms", 14417920},
    {"motion.t4hPeekDelay", "50", "ms", 3276800},
    {"motion.t4hPeek", "200", "ms", 13107200},
    {"motion.t4mDelay", "-12", "ms", -786432},
    {"motion.t4m", "360", "ms", 23592960},
    {"motion.t4mFade", "233", "ms", 15269888},
    {"motion.morphPop", "400", "ms", 26214400},
    {"motion.morphPush", "450", "ms", 29491200},
    {"motion.t3mTileDelay", "-44", "ms", -2883584},
    {"motion.t3mTile", "595", "ms", 38993920},
    {"motion.t3mLabelDelay", "-16", "ms", -1048576},
    {"motion.t3mLabel", "510", "ms", 33423360},
    {"motion.t3mBaseDelay", "14", "ms", 917504},
    {"motion.t3mBase", "600", "ms", 39321600},
    {"motion.t3mFadeDelay", "634", "ms", 41549824},
    {"motion.t3mFade", "133", "ms", 8716288},
    {"motion.wordHoldMax", "167", "ms", 10944512},
    {"motion.t4hBox", "300", "ms", 19660800},
    {"motion.contentAfter", "50", "ms", 3276800},
    {"motion.rowsDy", "0.79", "ratio", 51773},
    {"motion.rowsYa", "15.9", "u", 1042022},
    {"motion.t4hRowsYa", "-54.6", "u", -3578266},
    {"motion.rowsDx", "20.5", "u", 1343488},
    {"motion.rows", "418", "ms", 27394048},
    {"motion.rowsT2", "385", "ms", 25231360},
    {"motion.rowsT3Fade", "284", "ms", 18612224},
    {"motion.rowsT3FadeDelay", "24", "ms", 1572864},
    {"motion.rowsT2Alpha", "0.6", "alpha", 39322},
    {"motion.rowsT2Fade", "132", "ms", 8650752},
    {"motion.contentHubRows", "zoom", "mode", 0},
    {"motion.contentPageRows", "zoom", "mode", 0},
    {"motion.leaveFade", "fade", "mode", 0},
    {"motion.contentZoom", "zoom", "mode", 0},
    {"motion.chromeSlide", "slide", "mode", 0},
    {"motion.headerForm", "zoom", "mode", 0},
    {"motion.t3mForm", "fade", "mode", 0},
    {"motion.tileBack", "250", "ms", 16384000},
    {"motion.t4aFade", "67", "ms", 4390912},
    {"motion.t3cFade", "100", "ms", 6553600},
    {"motion.t3cBackDelay", "300", "ms", 19660800},
    {"motion.t3cBack", "167", "ms", 10944512},
    {"motion.wordForm", "morph", "mode", 0},
    {"motion.wordSample", "nearest", "mode", 0},
    {"motion.slices", "2", "count", 131072},
    {"motion.slicesAlbums", "2", "count", 131072},
    {"motion.slicesSettings", "2", "count", 131072},
    {"motion.pivotOut", "133", "ms", 8716288},
    {"motion.pivotStrip", "236", "ms", 15466496},
    {"motion.pivotLabel", "0", "ms", 0},
    {"motion.pivotRows", "175", "ms", 11468800},
    {"motion.pivotPaneSpeed", "450", "u_per_s", 29491200},
    {"motion.pivotHeaderParallax", "0", "ratio", 0},
    {"motion.pivotRowInShift", "41", "u", 2686976},
    {"motion.pivotRowFade", "175", "ms", 11468800},
    {"motion.quickplay", "445", "ms", 29163520},
    {"motion.quickplayAngle", "-6", "deg", -393216},
    {"motion.quickplayScale", "0.445", "ratio", 29164},
    {"motion.quickplayAlpha", "0.6", "alpha", 39322},
    {"motion.quickplayMenuInset", "83.3", "u", 5459149},
    {"motion.quickplayMenuX", "156.7", "u", 10269491},
    {"motion.quickplayMenuY", "156.6", "u", 10262938},
    {"motion.nowPlayingIn", "300", "ms", 19660800},
    {"motion.nowPlayingScale", "0.9", "ratio", 58982},
    {"motion.nowPlayingOriginX", "0.4", "ratio", 26214},
    {"motion.nowPlayingOriginY", "0.5", "ratio", 32768},
    {"motion.nowPlayingFade", "300", "ms", 19660800},
    {"motion.npDark", "50", "ms", 3276800},
    {"motion.t8OutDelay", "-12", "ms", -786432},
    {"motion.t8Out", "162", "ms", 10616832},
    {"motion.t8OutAngle", "40.0", "deg", 2621440},
    {"motion.t8OutEnd", "217", "ms", 14221312},
    {"motion.t8OutHinge", "-151.6", "u", -9935258},
    {"motion.t8OutEye", "0.5029", "ratio", 32958},
    {"motion.t8InFade", "33", "ms", 2162688},
    {"motion.t8InEye", "0.4642", "ratio", 30422},
    {"motion.t8InD", "1155", "u", 75694080},
    {"motion.t8QpHinge", "-66.2", "u", -4338483},
    {"motion.t8QpD", "835.2", "u", 54735667},
    {"motion.t8QpEye", "0.5052", "ratio", 33109},
    {"motion.t8QpCam", "143.1", "u", 9378202},
    {"motion.t8PeekHinge", "-132.9", "u", -8709734},
    {"motion.t8PeekD", "1042.6", "u", 68327834},
    {"motion.t8PeekEye", "52", "u", 3407872},
    {"motion.t7Fade", "333", "ms", 21823488},
    {"motion.t7Rest", "350", "ms", 22937600},
    {"motion.t7PlaneAngle", "47.6", "deg", 3119514},
    {"motion.t7PlaneHold", "356", "ms", 23330816},
    {"motion.t7PlaneLand", "748", "ms", 49020928},
    {"motion.t7SlideX", "-157.0", "u", -10289152},
    {"motion.t7SlideHold", "231", "ms", 15138816},
    {"motion.t7SlideLand", "639", "ms", 41877504},
    {"motion.t7HingeFrom", "-91.0", "u", -5963776},
    {"motion.t7HingeHold", "576", "ms", 37748736},
    {"motion.t7HingeLand", "711", "ms", 46596096},
    {"motion.t7HingeTo", "45.8", "u", 3001549},
    {"motion.t7EyeY", "0.5125", "ratio", 33587},
    {"motion.t7EyeX", "0.5", "ratio", 32768},
    {"motion.t7Persp", "768", "u", 50331648},
    {"motion.t7PaneD", "950", "u", 62259200},
    {"motion.depthSub", "-18", "u", -1179648},
    {"motion.depthTile", "-52", "u", -3407872},
    {"motion.npRowZ", "-30", "u", -1966080},
    {"motion.t7PartArtist", "17", "ms", 1114112},
    {"motion.t7PartAlbum", "33", "ms", 2162688},
    {"motion.t7PartTitle", "50", "ms", 3276800},
    {"motion.t7PartRings", "50", "ms", 3276800},
    {"motion.t7PartTimeR", "67", "ms", 4390912},
    {"motion.t7PartTimeL", "100", "ms", 6553600},
    {"motion.t7PartShuffle", "133", "ms", 8716288},
    {"motion.t7PartNext", "150", "ms", 9830400},
    {"motion.t7LandArtist", "334", "ms", 21889024},
    {"motion.t7LandAlbum", "267", "ms", 17498112},
    {"motion.t7LandTitle", "317", "ms", 20774912},
    {"motion.t7LandRings", "334", "ms", 21889024},
    {"motion.t7LandTimeR", "317", "ms", 20774912},
    {"motion.t7LandTimeL", "317", "ms", 20774912},
    {"motion.t7LandShuffle", "300", "ms", 19660800},
    {"motion.t7LandNext", "317", "ms", 20774912},
    {"motion.t7Status", "317", "ms", 20774912},
    {"motion.t7Hinge", "-89.1", "u", -5839258},
    {"motion.t7Eye", "0.5148", "ratio", 33738},
    {"motion.t7PaneEnd", "334", "ms", 21889024},
    {"motion.t7PaneInk", "300", "ms", 19660800},
    {"motion.t7HomeEye", "188.2", "u", 12333875},
    {"motion.t7RowDelay", "18", "ms", 1179648},
    {"motion.t7HomeRowStart", "67", "ms", 4390912},
    {"motion.t7HomeArtist", "-17", "ms", -1114112},
    {"motion.t7HomeTimeL", "60", "ms", 3932160},
    {"motion.t7HomeStatus", "283", "ms", 18546688},
    {"motion.t7FrontRingStart", "-17", "ms", -1114112},
    {"motion.t7FrontPaneEnd", "351", "ms", 23003136},
    {"motion.t7AlbSlideIn", "83", "ms", 5439488},
    {"motion.t7AlbSlideInX", "62.9", "u", 4122214},
    {"motion.t7AlbSlide", "167", "ms", 10944512},
    {"motion.t7AlbSlideX", "220.5", "u", 14450688},
    {"motion.t7AlbFade", "83", "ms", 5439488},
    {"motion.t7AlbFadeA", "0.75", "alpha", 49152},
    {"motion.t7AlbRowsGone", "100", "ms", 6553600},
    {"motion.t7AlbRow1Gone", "140", "ms", 9175040},
    {"motion.t7AlbEnd", "167", "ms", 10944512},
    {"motion.t7DetailStep", "3.9", "u", 255590},
    {"motion.t7DetailDim", "33", "ms", 2162688},
    {"motion.t7Detail17Pivot", "0.34", "alpha", 22282},
    {"motion.t7Detail17Name", "0.25", "alpha", 16384},
    {"motion.t7Detail17Ring0", "0.74", "alpha", 48497},
    {"motion.t7Detail17Ring1", "0.89", "alpha", 58327},
    {"motion.t7Detail17Ring2", "0.95", "alpha", 62259},
    {"motion.t7Detail17Label", "0.70", "alpha", 45875},
    {"motion.t7DetailHeadV", "630", "u_per_s", 41287680},
    {"motion.t7DetailEnd", "83", "ms", 5439488},
    {"motion.npIn", "turn", "mode", 0},
    {"motion.npPace", "1", "count", 65536},
    {"motion.npSlices", "2", "count", 131072},
    {"motion.npContentDelay", "200", "ms", 13107200},
    {"motion.npSlideLand", "550", "ms", 36044800},
    {"motion.npSlideTextDelay", "217", "ms", 14221312},
    {"motion.variantFade", "380", "ms", 24903680},
    {"motion.sheet", "264", "ms", 17301504},
    {"motion.sheetFade", "196", "ms", 12845056},
    {"motion.sheetScrimIn", "288", "ms", 18874368},
    {"motion.sheetScrim", "0.55", "alpha", 36045},
    {"motion.sheetClose", "176", "ms", 11534336},
    {"motion.sheetCloseFade", "188", "ms", 12320768},
    {"motion.sheetScrimOut", "220", "ms", 14417920},
    {"motion.dialog", "300", "ms", 19660800},
    {"motion.dialogHide", "150", "ms", 9830400},
    {"motion.dialogScale", "0.9", "ratio", 58982},
    {"motion.dialogScrim", "0.96", "alpha", 62915},
    {"motion.panelRise", "44", "u", 2883584},
    {"motion.panelInDelay", "7", "ms", 458752},
    {"motion.panelIn", "123", "ms", 8060928},
    {"motion.panelFadeDelay", "19", "ms", 1245184},
    {"motion.panelFade", "174", "ms", 11403264},
    {"motion.panelOutLead", "15", "ms", 983040},
    {"motion.panelOutSpeed", "316", "u_per_s", 20709376},
    {"motion.panelOutFadeLead", "6", "ms", 393216},
    {"motion.panelOutFade", "132", "ms", 8650752},
    {"motion.swivelIn", "350", "ms", 22937600},
    {"motion.swivelOut", "250", "ms", 16384000},
    {"motion.swivelAngle", "30", "deg", 1966080},
    {"motion.swivelDim", "0.4", "alpha", 26214},
    {"motion.swivelHingeY", "160", "u", 10485760},
    {"motion.jumpPageOut", "150", "ms", 9830400},
    {"motion.jumpInDelay", "6", "ms", 393216},
    {"motion.jumpRiseIn", "166", "ms", 10878976},
    {"motion.jumpIn", "200", "ms", 13107200},
    {"motion.jumpCloseRise", "86", "u", 5636096},
    {"motion.jumpCloseIn", "168", "ms", 11010048},
    {"motion.jumpOut", "138", "ms", 9043968},
    {"motion.jumpPageInDelay", "86", "ms", 5636096},
    {"motion.jumpPageIn", "105", "ms", 6881280},
    {"motion.jumpScrollCut", "626", "u", 41025536},
    {"motion.jumpScrollRest", "22", "u", 1441792},
    {"motion.jumpScroll", "600", "ms", 39321600},
    {"jump.emptyAlpha", "0.06", "alpha", 3932},
    {"motion.saver", "380", "ms", 24903680},
    {"motion.focusAlpha", "200", "ms", 13107200},
    {"motion.scroll", "100", "ms", 6553600},
    {"motion.page", "500", "ms", 32768000},
    {"motion.press", "100", "ms", 6553600},
    {"motion.pressScale", "0.96", "ratio", 62915},
    {"motion.touchReturnDelay", "200", "ms", 13107200},
    {"motion.pressGlow", "50", "ms", 3276800},
    {"motion.flingRetention", "0.95", "ratio", 62259},
    {"motion.flingTick", "16", "ms", 1048576},
    {"motion.flingWindow", "33", "ms", 2162688},
    {"motion.flingMaxStep", "33", "ms", 2162688},
    {"motion.listFlingRetention", "0.861", "ratio", 56426},
    {"motion.qpFlingRetention", "0.972", "ratio", 63701},
    {"motion.qpFlingStop", "50", "u_per_s", 3276800},
    {"motion.qpFlingScale", "0.81", "ratio", 53084},
    {"motion.listFlingStop", "106", "u_per_s", 6946816},
    {"motion.listFlingKnee", "982", "u_per_s", 64356352},
    {"motion.listFlingHardRetention", "0.986", "ratio", 64618},
    {"motion.listFlingOnsetStep", "0.02", "ratio", 1311},
    {"motion.overscrollLead", "7", "ms", 458752},
    {"motion.overscrollCap", "7.1", "u", 465306},
    {"motion.overscrollBackQp", "100", "ms", 6553600},
    {"motion.overscrollReleaseQp", "380", "ms", 24903680},
    {"motion.overscrollBackList", "95", "ms", 6225920},
    {"motion.overscrollLand", "0.1", "u", 6554},
    {"motion.toggle", "400", "ms", 26214400},
    {"motion.toggleScale", "0.7", "ratio", 45875},
    {"motion.toggleSwap", "200", "ms", 13107200},
    {"motion.idle", "5000", "ms", 327680000},
    {"motion.idleFade", "380", "ms", 24903680},
    {"motion.idleAlpha", "0.4", "alpha", 26214},
    {"motion.progress", "250", "ms", 16384000},
    {"motion.elapsedTick", "1000", "ms", 65536000},
    {"motion.valueChange", "200", "ms", 13107200},
    {"motion.valueDip", "0.2", "alpha", 13107},
    {"motion.pairConnectedHold", "400", "ms", 26214400},
    {"motion.pulse.t1", "200", "ms", 13107200},
    {"motion.pulse.s1", "1", "ratio", 65536},
    {"motion.pulse.t2", "400", "ms", 26214400},
    {"motion.pulse.s2", "1.4", "ratio", 91750},
    {"motion.pulse.t3", "600", "ms", 39321600},
    {"motion.pulse.s3", "0.8", "ratio", 52429},
    {"motion.pulse.t4", "800", "ms", 52428800},
    {"motion.pulse.s4", "1", "ratio", 65536},
    {"motion.volumeShow", "200", "ms", 13107200},
    {"motion.volumeHide", "1500", "ms", 98304000},
    {"motion.volumeFade", "380", "ms", 24903680},
    {"motion.volumeOpen", "267", "ms", 17498112},
    {"motion.volumeScrimLead", "22", "ms", 1441792},
    {"motion.volumeGroup", "298", "ms", 19529728},
    {"motion.volumeGroupLead", "19", "ms", 1245184},
    {"motion.volumeGroupScale", "0.8", "ratio", 52429},
    {"motion.volumeGroupFade", "260", "ms", 17039360},
    {"motion.volumeNumberAt", "6", "ms", 393216},
    {"motion.volumeNumberIn", "243", "ms", 15925248},
    {"motion.volumeExitAt", "6", "ms", 393216},
    {"motion.volumeExitIn", "243", "ms", 15925248},
    {"motion.volumeTextAt", "130", "ms", 8519680},
    {"motion.volumeTextSlide", "151", "ms", 9895936},
    {"motion.volumeTextShift", "19", "u", 1245184},
    {"motion.volumeTextFadeAt", "109", "ms", 7143424},
    {"motion.volumeTextFadeIn", "151", "ms", 9895936},
    {"motion.volumeTextOut", "67", "ms", 4390912},
    {"motion.volumeTextOutFade", "83", "ms", 5439488},
    {"motion.volumeTextInAt", "100", "ms", 6553600},
    {"motion.volumeTextIn", "141", "ms", 9240576},
    {"motion.volumeTextInFade", "150", "ms", 9830400},
    {"motion.volumeTextOutShift", "41", "u", 2686976},
    {"motion.volumeTextInShift", "22.4", "u", 1468006},
    {"motion.volumeTextTitleOut", "0.5", "ratio", 32768},
    {"motion.volumeTextTitleIn", "2.0", "ratio", 131072},
    {"motion.volumeOpenEnd", "282", "ms", 18481152},
    {"motion.volumeCloseSlowK", "0.98", "ratio", 64225},
    {"motion.volumeCloseK", "0.96", "ratio", 62915},
    {"motion.volumeCloseSize", "0.92", "ratio", 60293},
    {"motion.volumeNumberHold", "700", "ms", 45875200},
    {"motion.volumeNumberFade", "520", "ms", 34078720},
    {"motion.volumeNumberBack", "236", "ms", 15466496},
    {"motion.seekNumberBack", "247", "ms", 16187392},
    {"motion.volumeRestHold", "2027", "ms", 132841472},
    {"motion.volumeRestSlow", "650", "ms", 42598400},
    {"motion.volumeRestLevel", "0.36", "ratio", 23593},
    {"motion.volumeRestFast", "104", "ms", 6815744},
    {"motion.volumeScrimOut", "267", "ms", 17498112},
    {"motion.volumeTouchClose", "70", "ms", 4587520},
    {"motion.volumeTouchScrim", "91", "ms", 5963776},
    {"motion.volumeTouchScrimLead", "20", "ms", 1310720},
    {"motion.volumePressOff", "100", "ms", 6553600},
    {"motion.seekReadoutIn", "214", "ms", 14024704},
    {"motion.volumeTiltIn", "100", "ms", 6553600},
    {"motion.volumeTiltInLead", "17", "ms", 1114112},
    {"motion.volumeTiltReturn", "100", "ms", 6553600},
    {"motion.volumeTiltTapLevel", "0.83", "ratio", 54395},
    {"motion.volumeTiltTapHold", "100", "ms", 6553600},
    {"motion.volumeTiltEye", "3.6", "ratio", 235930},
    {"motion.toastHold", "3500", "ms", 229376000},
    {"motion.toastOut", "181", "ms", 11862016},
    {"motion.toastOutAt", "2", "ms", 131072},
    {"motion.toastOutMove", "136", "ms", 8912896},
    {"motion.toastOutMoveAt", "8", "ms", 524288},
    {"motion.toastTravel", "43", "u", 2818048},
    {"motion.toastRise", "100", "ms", 6553600},
    {"motion.lyricSlide", "350", "ms", 22937600},
    {"motion.listChange", "175", "ms", 11468800},
    {"motion.listChangeShift", "-41", "u", -2686976},
    {"motion.saverWordDelayMin", "570", "ms", 37355520},
    {"motion.saverWordDelayMax", "1420", "ms", 93061120},
    {"motion.saverWordEntry", "450", "ms", 29491200},
    {"motion.saverWordEntryShift", "66.7", "u", 4371251},
    {"motion.saverWordFadeIn", "425", "ms", 27852800},
    {"mvLyric", "24", "u", 1572864},
    {"mvChorus", "30", "u", 1966080},
    {"mvBigMax", "60", "u", 3932160},
    {"mvBigRows", "3", "count", 196608},
    {"mvBigBand", "0.35", "ratio", 22938},
    {"mvLead", "60", "u", 3932160},
    {"mvLeadGap", "0.25", "em", 16384},
    {"mvBigY", "0.71", "ratio", 46531},
    {"mvSmallY", "0.50", "ratio", 32768},
    {"mvWiden", "0.25", "ratio", 16384},
    {"motion.mvWiden", "500", "ms", 32768000},
    {"mvSub", "14", "u", 917504},
    {"mvStep", "2", "u", 131072},
    {"mvVertTrack", "0.00", "em", 0},
    {"mvBlockX", "2.1", "em", 137626},
    {"mvBlockY", "1.5", "em", 98304},
    {"mvRule", "1", "px", 65536},
    {"mvRuleGap", "10.3", "u", 675021},
    {"mvRuleOver", "5.3", "u", 347341},
    {"mvRuleA", "0.60", "alpha", 39322},
    {"mvCard", "13", "u", 851968},
    {"mvCardTracking", "6", "u", 393216},
    {"mvCardRule", "1", "px", 65536},
    {"mvCardNameTracking", "0.30", "em", 19661},
    {"mvCardY", "0.93", "ratio", 60948},
    {"mvPillPadX", "1.0", "em", 65536},
    {"mvPillPadY", "0.35", "em", 22938},
    {"motion.mvCardFade", "250", "ms", 16384000},
    {"motion.mvPageFloor", "1500", "ms", 98304000},
    {"motion.mvStagger", "125", "ms", 8192000},
    {"motion.mvLeadStep", "83", "ms", 5439488},
    {"motion.mvLeadType", "167", "ms", 10944512},
    {"mvSpread", "0.60", "ratio", 39322},
    {"mvDenseSpread", "0.25", "ratio", 16384},
    {"mvScatter", "0.60", "em", 39322},
    {"motion.mvScatterIn", "150", "ms", 9830400},
    {"motion.mvScatterMove", "600", "ms", 39321600},
    {"motion.mvSmallIn", "250", "ms", 16384000},
    {"motion.mvOut", "250", "ms", 16384000},
    {"motion.mvOverlap", "83", "ms", 5439488},
    {"mvZoom", "1.35", "ratio", 88474},
    {"motion.mvGap", "12000", "ms", 786432000},
    {"mvGapPull", "0.67", "ratio", 43909},
    {"motion.mvCut", "125", "ms", 8192000},
    {"motion.mvShotMin", "1900", "ms", 124518400},
    {"motion.mvShotMax", "12600", "ms", 825753600},
    {"mvShotApart", "0.5", "ratio", 32768},
    {"mvShotOverlap", "0.3", "ratio", 19661},
    {"motion.mvLineless", "3900", "ms", 255590400},
    {"motion.mvGapShot", "15500", "ms", 1015808000},
    {"motion.mvOpen", "1790", "ms", 117309440},
    {"mvHoldPan", "0.0065", "ratio", 426},
    {"mvPanRamp", "7.7", "ratio", 504627},
    {"motion.mvPanRamp", "600", "ms", 39321600},
    {"motion.mvFacePan", "6400", "ms", 419430400},
    {"mvFaceCap", "0.18", "ratio", 11796},
    {"mvReframe", "1.61", "ratio", 105513},
    {"motion.mvReframe", "1950", "ms", 127795200},
    {"motion.mvReframeEnd", "7000", "ms", 458752000},
    {"mvTilt", "0.26", "ratio", 17039},
    {"motion.mvTilt", "1600", "ms", 104857600},
    {"mvRoll", "8.3", "deg", 543949},
    {"motion.mvRoll", "2750", "ms", 180224000},
    {"motion.mvDense", "2500", "ms", 163840000},
    {"mvChorusRun", "2", "count", 131072},
    {"mvBlurLevels", "3", "count", 196608},
    {"mvBlur", "1.5", "u", 98304},
    {"color.mvWhite", "#EEF9FB", "rgb", 0xEEF9FB},
    {"mvDarkL", "70", "lstar", 4587520},
    {"mvDarkFlat", "15", "lstar", 983040},
    {"mvDarkC", "17", "chroma", 1114112},
    {"mvDarkCOver", "10", "chroma", 655360},
    {"mvHueC", "12", "chroma", 786432},
    {"mvHueRamp", "8", "chroma", 524288},
    {"mvHueShare", "0.05", "ratio", 3277},
    {"mvHueShareMin", "0.01", "ratio", 655},
    {"mvPanelC", "24", "chroma", 1572864},
    {"mvPageC", "30", "chroma", 1966080},
    {"mvPageL", "26", "lstar", 1703936},
    {"mvPageLMax", "47", "lstar", 3080192},
    {"mvRimC", "4", "chroma", 262144},
    {"mvDarkL0", "36", "lstar", 2359296},
    {"mvDarkMin", "6", "lstar", 393216},
    {"mvDarkStep", "2", "lstar", 131072},
    {"mvContrast", "4.5", "ratio", 294912},
    {"mvHalo", "0.75", "u", 49152},
    {"mvHaloFade", "1.6", "u", 104858},
    {"mvHaloDark", "20", "luma", 1310720},
    {"mvLegible", "24", "u", 1572864},
    {"mvLegibleA", "0.625", "alpha", 40960},
    {"mvGrid", "16", "count", 1048576},
    {"mvBands", "8", "count", 524288},
    {"mvFlash", "0.97", "alpha", 63570},
    {"motion.mvFlashUp", "125", "ms", 8192000},
    {"motion.mvFlashHold", "83", "ms", 5439488},
    {"motion.mvFlashDown", "375", "ms", 24576000},
    {"motion.mvExpoE1", "-146", "ms", -9568256},
    {"mvExpoE1G", "1.00", "ratio", 65536},
    {"mvExpoE1L", "7", "luma", 458752},
    {"motion.mvExpoE2", "-104", "ms", -6815744},
    {"mvExpoE2G", "0.93", "ratio", 60948},
    {"mvExpoE2L", "63", "luma", 4128768},
    {"motion.mvExpoE3", "-63", "ms", -4128768},
    {"mvExpoE3G", "0.94", "ratio", 61604},
    {"mvExpoE3L", "93", "luma", 6094848},
    {"motion.mvExpoE4", "-21", "ms", -1376256},
    {"mvExpoE4G", "0.83", "ratio", 54395},
    {"mvExpoE4L", "133", "luma", 8716288},
    {"motion.mvExpoE5", "21", "ms", 1376256},
    {"mvExpoE5G", "0.10", "ratio", 6554},
    {"mvExpoE5L", "224", "luma", 14680064},
    {"motion.mvExpoE6", "83", "ms", 5439488},
    {"mvExpoE6G", "0.89", "ratio", 58327},
    {"mvExpoE6L", "64", "luma", 4194304},
    {"motion.mvExpoE7", "167", "ms", 10944512},
    {"mvExpoE7G", "0.57", "ratio", 37356},
    {"mvExpoE7L", "150", "luma", 9830400},
    {"motion.mvExpoE8", "271", "ms", 17760256},
    {"mvExpoE8G", "1.28", "ratio", 83886},
    {"mvExpoE8L", "-16", "luma", -1048576},
    {"motion.mvExpoE9", "479", "ms", 31391744},
    {"mvExpoE9G", "1.00", "ratio", 65536},
    {"mvExpoE9L", "0", "luma", 0},
    {"motion.mvExpoS1", "-396", "ms", -25952256},
    {"mvExpoS1G", "0.96", "ratio", 62915},
    {"mvExpoS1L", "9", "luma", 589824},
    {"motion.mvExpoS2", "-104", "ms", -6815744},
    {"mvExpoS2G", "0.78", "ratio", 51118},
    {"mvExpoS2L", "55", "luma", 3604480},
    {"motion.mvExpoS3", "-63", "ms", -4128768},
    {"mvExpoS3G", "0.51", "ratio", 33423},
    {"mvExpoS3L", "119", "luma", 7798784},
    {"motion.mvExpoS4", "-21", "ms", -1376256},
    {"mvExpoS4G", "0.33", "ratio", 21627},
    {"mvExpoS4L", "167", "luma", 10944512},
    {"motion.mvExpoS5", "21", "ms", 1376256},
    {"mvExpoS5G", "0.03", "ratio", 1966},
    {"mvExpoS5L", "245", "luma", 16056320},
    {"motion.mvExpoS6", "104", "ms", 6815744},
    {"mvExpoS6G", "0.03", "ratio", 1966},
    {"mvExpoS6L", "245", "luma", 16056320},
    {"motion.mvExpoS7", "146", "ms", 9568256},
    {"mvExpoS7G", "0.21", "ratio", 13763},
    {"mvExpoS7L", "200", "luma", 13107200},
    {"motion.mvExpoS8", "354", "ms", 23199744},
    {"mvExpoS8G", "0.60", "ratio", 39322},
    {"mvExpoS8L", "121", "luma", 7929856},
    {"motion.mvExpoS9", "604", "ms", 39583744},
    {"mvExpoS9G", "0.83", "ratio", 54395},
    {"mvExpoS9L", "55", "luma", 3604480},
    {"motion.mvExpoS10", "979", "ms", 64159744},
    {"mvExpoS10G", "1.00", "ratio", 65536},
    {"mvExpoS10L", "0", "luma", 0},
    {"motion.mvExpoC1", "-104", "ms", -6815744},
    {"mvExpoC1G", "0.84", "ratio", 55050},
    {"mvExpoC1L", "40", "luma", 2621440},
    {"motion.mvExpoC2", "-63", "ms", -4128768},
    {"mvExpoC2G", "0.56", "ratio", 36700},
    {"mvExpoC2L", "99", "luma", 6488064},
    {"motion.mvExpoC3", "-21", "ms", -1376256},
    {"mvExpoC3G", "0.35", "ratio", 22938},
    {"mvExpoC3L", "146", "luma", 9568256},
    {"motion.mvExpoC4", "21", "ms", 1376256},
    {"mvExpoC4G", "0.17", "ratio", 11141},
    {"mvExpoC4L", "208", "luma", 13631488},
    {"motion.mvExpoC5", "104", "ms", 6815744},
    {"mvExpoC5G", "0.26", "ratio", 17039},
    {"mvExpoC5L", "193", "luma", 12648448},
    {"motion.mvExpoC6", "146", "ms", 9568256},
    {"mvExpoC6G", "0.71", "ratio", 46531},
    {"mvExpoC6L", "68", "luma", 4456448},
    {"motion.mvExpoC7", "188", "ms", 12320768},
    {"mvExpoC7G", "0.80", "ratio", 52429},
    {"mvExpoC7L", "47", "luma", 3080192},
    {"motion.mvExpoC8", "229", "ms", 15007744},
    {"mvExpoC8G", "0.87", "ratio", 57016},
    {"mvExpoC8L", "31", "luma", 2031616},
    {"motion.mvExpoC9", "271", "ms", 17760256},
    {"mvExpoC9G", "1.00", "ratio", 65536},
    {"mvExpoC9L", "0", "luma", 0},
    {"motion.mvExpoG1", "-63", "ms", -4128768},
    {"mvExpoG1G", "0.92", "ratio", 60293},
    {"mvExpoG1L", "30", "luma", 1966080},
    {"motion.mvExpoG2", "-21", "ms", -1376256},
    {"mvExpoG2G", "0.54", "ratio", 35389},
    {"mvExpoG2L", "110", "luma", 7208960},
    {"motion.mvExpoG3", "21", "ms", 1376256},
    {"mvExpoG3G", "0.19", "ratio", 12452},
    {"mvExpoG3L", "205", "luma", 13434880},
    {"motion.mvExpoG4", "104", "ms", 6815744},
    {"mvExpoG4G", "0.42", "ratio", 27525},
    {"mvExpoG4L", "152", "luma", 9961472},
    {"motion.mvExpoG5", "146", "ms", 9568256},
    {"mvExpoG5G", "1.28", "ratio", 83886},
    {"mvExpoG5L", "-70", "luma", -4587520},
    {"motion.mvExpoG6", "188", "ms", 12320768},
    {"mvExpoG6G", "1.15", "ratio", 75366},
    {"mvExpoG6L", "-38", "luma", -2490368},
    {"motion.mvExpoG7", "229", "ms", 15007744},
    {"mvExpoG7G", "1.00", "ratio", 65536},
    {"mvExpoG7L", "0", "luma", 0},
    {"motion.mvShotMix", "125", "ms", 8192000},
    {"motion.mvShotInE", "42", "ms", 2752512},
    {"motion.mvShotInS", "125", "ms", 8192000},
    {"mvVignetteY", "0.30", "ratio", 19661},
    {"mvVignetteYA", "0.32", "alpha", 20972},
    {"mvVignetteX", "0.20", "ratio", 13107},
    {"mvVignetteXA", "0.23", "alpha", 15073},
    {"mvLeakA", "0.12", "alpha", 7864},
    {"motion.mvLeak", "12000", "ms", 786432000},
    {"mvGrainA", "0.08", "alpha", 5243},
    {"motion.mvGrainStep", "42", "ms", 2752512},
    {"mvGrainEvery", "64", "count", 4194304},
    {"mvGrainLo", "0.50", "alpha", 32768},
    {"mvLeakW", "0.60", "ratio", 39322},
    {"mvLeakH", "0.45", "ratio", 29491},
    {"mvLeakX", "0.55", "ratio", 36045},
    {"mvLeakSwing", "0.25", "ratio", 16384},
    {"mvLeakY", "0.35", "ratio", 22938},
    {"mvSubject", "2", "count", 131072},
    {"mvBandCol", "2", "count", 131072},
    {"mvCardGap", "0.25", "ratio", 16384},
    {"saverGiant", "214", "u", 14024704},
    {"saverGiantDigits", "138", "u", 9043968},
    {"saverGiantCjk", "136", "u", 8912896},
    {"saverLarge", "90.7", "u", 5944115},
    {"saverLargeBlack", "92.7", "u", 6075187},
    {"saverLargeCjk", "52", "u", 3407872},
    {"saverDigits", "56", "u", 3670016},
    {"saverRow", "37.7", "u", 2470707},
    {"saverRowE", "38", "u", 2490368},
    {"saverSmall", "19", "u", 1245184},
    {"saverSmallE", "19.7", "u", 1291059},
    {"saverB1Size", "170.7", "u", 11186995},
    {"saverD4Size", "206.7", "u", 13546291},
    {"saverF2Size", "88.5", "u", 5799936},
    {"saverS1Size", "33.3", "u", 2182349},
    {"saverS4Size", "79.1", "u", 5183898},
    {"saverS5Size", "42.9", "u", 2811494},
    {"saverTileA5", "133.9", "u", 8775270},
    {"saverTileB5", "94", "u", 6160384},
    {"saverTileB7", "94.7", "u", 6206259},
    {"saverTileD5", "100", "u", 6553600},
    {"saverTileD6", "94.7", "u", 6206259},
    {"saverTileE5", "41", "u", 2686976},
    {"saverTileE5Tall", "41.4", "u", 2713190},
    {"saverTileF4", "68.7", "u", 4502323},
    {"saverTileH1", "163.7", "u", 10728243},
    {"saverTileH7", "101.7", "u", 6665011},
    {"saverTileS3", "105.3", "u", 6900941},
    {"saverTileS", "41", "u", 2686976},
    {"saverTileM", "68.7", "u", 4502323},
    {"saverTileL", "95", "u", 6225920},
    {"saverTileK3", "164.7", "u", 10793779},
    {"saverTileK6", "62.7", "u", 4109107},
    {"saverTileP4", "75.3", "u", 4934861},
    {"saverTileR4", "131.3", "u", 8604877},
    {"saverTileS6", "40.0", "u", 2621440},
    {"saverR1Size", "58.1", "u", 3807642},
    {"saverR3Size", "75.3", "u", 4934861},
    {"motion.saverA1Speed", "-18.7", "u_per_s", -1225523},
    {"motion.saverA1In", "0", "s", 0},
    {"motion.saverA1Whoosh", "1399.0", "u_per_s", 91684864},
    {"motion.saverA2Speed", "14.2", "u_per_s", 930611},
    {"motion.saverA2In", "2.20", "s", 144179},
    {"motion.saverA2Whoosh", "1003.0", "u_per_s", 65732608},
    {"motion.saverA3Speed", "-22.2", "u_per_s", -1454899},
    {"motion.saverA3In", "9.24", "s", 605553},
    {"motion.saverA3Whoosh", "895.0", "u_per_s", 58654720},
    {"motion.saverA4Speed", "-8.3", "u_per_s", -543949},
    {"motion.saverA4In", "46.30", "s", 3034317},
    {"motion.saverA4Whoosh", "715.0", "u_per_s", 46858240},
    {"motion.saverA5Speed", "-14.55", "u_per_s", -953549},
    {"motion.saverA5In", "39.83", "s", 2610299},
    {"motion.saverA5Whoosh", "1119.0", "u_per_s", 73334784},
    {"motion.saverA6Speed", "6.4", "u_per_s", 419430},
    {"motion.saverA6In", "57.6", "s", 3774874},
    {"motion.saverA6Whoosh", "1201.0", "u_per_s", 78708736},
    {"motion.saverA7Speed", "9.6", "u_per_s", 629146},
    {"motion.saverA7In", "62.68", "s", 4107796},
    {"motion.saverA7Whoosh", "960.0", "u_per_s", 62914560},
    {"motion.saverA8Speed", "-24.1", "u_per_s", -1579418},
    {"motion.saverA8In", "3.22", "s", 211026},
    {"motion.saverA8Whoosh", "1201.0", "u_per_s", 78708736},
    {"motion.saverB1Speed", "16.1", "u_per_s", 1055130},
    {"motion.saverB1In", "2.357", "s", 154468},
    {"motion.saverB1Whoosh", "1199.0", "u_per_s", 78577664},
    {"motion.saverB2Speed", "-17.4", "u_per_s", -1140326},
    {"motion.saverB2In", "7.357", "s", 482148},
    {"motion.saverB2Whoosh", "879.0", "u_per_s", 57606144},
    {"motion.saverB3Speed", "21.4", "u_per_s", 1402470},
    {"motion.saverB3In", "57.602", "s", 3775005},
    {"motion.saverB3Whoosh", "703.0", "u_per_s", 46071808},
    {"motion.saverB4Speed", "-14.2", "u_per_s", -930611},
    {"motion.saverB4In", "29.357", "s", 1923940},
    {"motion.saverB4Whoosh", "562.0", "u_per_s", 36831232},
    {"motion.saverB5Speed", "-20.6", "u_per_s", -1350042},
    {"motion.saverB5In", "49.64", "s", 3253207},
    {"motion.saverB5Whoosh", "703.0", "u_per_s", 46071808},
    {"motion.saverB6Speed", "10.6", "u_per_s", 694682},
    {"motion.saverB6In", "12.357", "s", 809828},
    {"motion.saverB6Whoosh", "562.0", "u_per_s", 36831232},
    {"motion.saverB7Speed", "34.3", "u_per_s", 2247885},
    {"motion.saverB7In", "0", "s", 0},
    {"motion.saverB7Whoosh", "703.0", "u_per_s", 46071808},
    {"motion.saverD1Speed", "-23.1", "u_per_s", -1513882},
    {"motion.saverD1In", "-0.026", "s", -1704},
    {"motion.saverD1Whoosh", "2042.0", "u_per_s", 133824512},
    {"motion.saverD2Speed", "-29.7", "u_per_s", -1946419},
    {"motion.saverD2In", "32.441", "s", 2126053},
    {"motion.saverD2Whoosh", "919.0", "u_per_s", 60227584},
    {"motion.saverD3Speed", "26.5", "u_per_s", 1736704},
    {"motion.saverD3In", "18.342", "s", 1202061},
    {"motion.saverD3Whoosh", "731.0", "u_per_s", 47906816},
    {"motion.saverD4Speed", "20.1", "u_per_s", 1317274},
    {"motion.saverD4In", "41.441", "s", 2715877},
    {"motion.saverD4Whoosh", "2433.0", "u_per_s", 159449088},
    {"motion.saverD5Speed", "16.9", "u_per_s", 1107558},
    {"motion.saverD5In", "43.441", "s", 2846949},
    {"motion.saverD5Whoosh", "1480.5", "u_per_s", 97026048},
    {"motion.saverD6Speed", "21.1", "u_per_s", 1382810},
    {"motion.saverD6In", "13.95", "s", 914227},
    {"motion.saverD6Whoosh", "1480.5", "u_per_s", 97026048},
    {"motion.saverE1Speed", "-28.4", "u_per_s", -1861222},
    {"motion.saverE1In", "0", "s", 0},
    {"motion.saverE1Whoosh", "595.0", "u_per_s", 38993920},
    {"motion.saverE2Speed", "27.8", "u_per_s", 1821901},
    {"motion.saverE2In", "1.96", "s", 128451},
    {"motion.saverE2Whoosh", "1131.0", "u_per_s", 74121216},
    {"motion.saverE3Speed", "11.7", "u_per_s", 766771},
    {"motion.saverE3In", "4.64", "s", 304087},
    {"motion.saverE3Whoosh", "611.0", "u_per_s", 40042496},
    {"motion.saverE4Speed", "-19.1", "u_per_s", -1251738},
    {"motion.saverE4In", "12.64", "s", 828375},
    {"motion.saverE4Whoosh", "1011.0", "u_per_s", 66256896},
    {"motion.saverE5Speed", "-15", "u_per_s", -983040},
    {"motion.saverE5In", "38.24", "s", 2506097},
    {"motion.saverE5Whoosh", "808.0", "u_per_s", 52953088},
    {"motion.saverE5On", "38.39", "s", 2515927},
    {"motion.saverE5Off", "52.92", "s", 3468165},
    {"motion.saverF1Speed", "25.1", "u_per_s", 1644954},
    {"motion.saverF1In", "0", "s", 0},
    {"motion.saverF1Whoosh", "1219.0", "u_per_s", 79888384},
    {"motion.saverF2Speed", "-19.1", "u_per_s", -1251738},
    {"motion.saverF2In", "0", "s", 0},
    {"motion.saverF2Whoosh", "2024.0", "u_per_s", 132644864},
    {"motion.saverF3Speed", "-14.1", "u_per_s", -924058},
    {"motion.saverF3In", "37.64", "s", 2466775},
    {"motion.saverF3Whoosh", "1618.5", "u_per_s", 106070016},
    {"motion.saverF4Speed", "16.9", "u_per_s", 1107558},
    {"motion.saverF4In", "27.45", "s", 1798963},
    {"motion.saverF4Whoosh", "1618.5", "u_per_s", 106070016},
    {"motion.saverF5Speed", "21.9", "u_per_s", 1435238},
    {"motion.saverF5In", "35.217", "s", 2307981},
    {"motion.saverF5Whoosh", "1618.5", "u_per_s", 106070016},
    {"motion.saverH1Speed", "-22.1", "u_per_s", -1448346},
    {"motion.saverH1In", "0", "s", 0},
    {"motion.saverH1Whoosh", "1297.0", "u_per_s", 85000192},
    {"motion.saverH3Speed", "-25.3", "u_per_s", -1658061},
    {"motion.saverH3In", "9.34", "s", 612106},
    {"motion.saverH3Whoosh", "1037.0", "u_per_s", 67960832},
    {"motion.saverH4Speed", "-28.6", "u_per_s", -1874330},
    {"motion.saverH4In", "0.60", "s", 39322},
    {"motion.saverH4Whoosh", "1622.0", "u_per_s", 106299392},
    {"motion.saverH5Speed", "-34.2", "u_per_s", -2241331},
    {"motion.saverH5In", "34.34", "s", 2250506},
    {"motion.saverH5Whoosh", "2028.0", "u_per_s", 132907008},
    {"motion.saverH6Speed", "21.7", "u_per_s", 1422131},
    {"motion.saverH6In", "11.91", "s", 780534},
    {"motion.saverH6Whoosh", "1297.0", "u_per_s", 85000192},
    {"motion.saverH7Speed", "10.8", "u_per_s", 707789},
    {"motion.saverH7In", "36.34", "s", 2381578},
    {"motion.saverH7Whoosh", "1622.0", "u_per_s", 106299392},
    {"motion.saverH8Speed", "-18.9", "u_per_s", -1238630},
    {"motion.saverH8In", "35.15", "s", 2303590},
    {"motion.saverH8Whoosh", "829.0", "u_per_s", 54329344},
    {"motion.saverS1Speed", "31.5", "u_per_s", 2064384},
    {"motion.saverS1In", "0", "s", 0},
    {"motion.saverS1Whoosh", "1031.0", "u_per_s", 67567616},
    {"motion.saverS2Speed", "-33.9", "u_per_s", -2221670},
    {"motion.saverS2In", "0", "s", 0},
    {"motion.saverS2Whoosh", "1031.0", "u_per_s", 67567616},
    {"motion.saverS3Speed", "29.4", "u_per_s", 1926758},
    {"motion.saverS3In", "9.34", "s", 612106},
    {"motion.saverS3Whoosh", "1031.0", "u_per_s", 67567616},
    {"motion.saverS4Speed", "-37.9", "u_per_s", -2483814},
    {"motion.saverS4In", "11.4", "s", 747110},
    {"motion.saverS4Whoosh", "1031.0", "u_per_s", 67567616},
    {"motion.saverS5Speed", "-33.1", "u_per_s", -2169242},
    {"motion.saverS5In", "19.4", "s", 1271398},
    {"motion.saverS5Whoosh", "824.0", "u_per_s", 54001664},
    {"motion.saverS6Speed", "-10.7", "u_per_s", -701235},
    {"motion.saverS6In", "34.4", "s", 2254438},
    {"motion.saverS6Whoosh", "1289.0", "u_per_s", 84475904},
    {"motion.saverS7Speed", "17.9", "u_per_s", 1173094},
    {"motion.saverS7In", "28.9", "s", 1893990},
    {"motion.saverS7Whoosh", "824.0", "u_per_s", 54001664},
    {"motion.saverK1Speed", "-26.9", "u_per_s", -1762918},
    {"motion.saverK1In", "0.30", "s", 19661},
    {"motion.saverK1Whoosh", "619.0", "u_per_s", 40566784},
    {"motion.saverK2Speed", "19.3", "u_per_s", 1264845},
    {"motion.saverK2In", "0", "s", 0},
    {"motion.saverK2Whoosh", "655.0", "u_per_s", 42926080},
    {"saverK2Roll", "121.5", "u", 7962624},
    {"motion.saverK3Speed", "-18.4", "u_per_s", -1205862},
    {"motion.saverK3In", "1.10", "s", 72090},
    {"motion.saverK3Whoosh", "819.0", "u_per_s", 53673984},
    {"motion.saverK4Speed", "-15.2", "u_per_s", -996147},
    {"motion.saverK4In", "31.06", "s", 2035548},
    {"motion.saverK4Whoosh", "1024.0", "u_per_s", 67108864},
    {"motion.saverK5Speed", "-37.7", "u_per_s", -2470707},
    {"motion.saverK5In", "38.80", "s", 2542797},
    {"motion.saverK5Whoosh", "1451.0", "u_per_s", 95092736},
    {"motion.saverK6Speed", "13.8", "u_per_s", 904397},
    {"motion.saverK6In", "55.80", "s", 3656909},
    {"motion.saverK6Whoosh", "819.0", "u_per_s", 53673984},
    {"motion.saverP1Speed", "-33.8", "u_per_s", -2215117},
    {"motion.saverP1In", "0", "s", 0},
    {"motion.saverP1Whoosh", "1078.7", "u_per_s", 70693683},
    {"motion.saverP2Speed", "36.6", "u_per_s", 2398618},
    {"motion.saverP2In", "6.70", "s", 439091},
    {"motion.saverP2Whoosh", "862.0", "u_per_s", 56492032},
    {"motion.saverP3Speed", "-19.5", "u_per_s", -1277952},
    {"motion.saverP3In", "16.70", "s", 1094451},
    {"motion.saverP3Whoosh", "1349.0", "u_per_s", 88408064},
    {"motion.saverP4Speed", "-16.3", "u_per_s", -1068237},
    {"motion.saverP4In", "27.20", "s", 1782579},
    {"motion.saverP4Whoosh", "862.0", "u_per_s", 56492032},
    {"motion.saverP5Speed", "29.9", "u_per_s", 1959526},
    {"motion.saverP5In", "33.20", "s", 2175795},
    {"motion.saverP5Whoosh", "1078.7", "u_per_s", 70693683},
    {"motion.saverR1Speed", "-24.9", "u_per_s", -1631846},
    {"motion.saverR1In", "0", "s", 0},
    {"motion.saverR1Whoosh", "332.0", "u_per_s", 21757952},
    {"motion.saverR2Speed", "-36.7", "u_per_s", -2405171},
    {"motion.saverR2In", "0", "s", 0},
    {"motion.saverR2Whoosh", "532.0", "u_per_s", 34865152},
    {"motion.saverR3Speed", "-20.6", "u_per_s", -1350042},
    {"motion.saverR3In", "2.20", "s", 144179},
    {"motion.saverR3Whoosh", "1000.0", "u_per_s", 65536000},
    {"motion.saverR4Speed", "-12.0", "u_per_s", -786432},
    {"motion.saverR4In", "9.20", "s", 602931},
    {"motion.saverR4Whoosh", "666.0", "u_per_s", 43646976},
    {"motion.saverJ1Speed", "18.6", "u_per_s", 1218970},
    {"motion.saverJ1In", "0.00", "s", 0},
    {"motion.saverJ1Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverJ2Speed", "-22.0", "u_per_s", -1441792},
    {"motion.saverJ2In", "21.47", "s", 1407058},
    {"motion.saverJ2Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverJ3Speed", "-26.0", "u_per_s", -1703936},
    {"motion.saverJ3In", "6.75", "s", 442368},
    {"motion.saverJ3Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverJ4Speed", "15.4", "u_per_s", 1009254},
    {"motion.saverJ4In", "0.00", "s", 0},
    {"motion.saverJ4Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverJ5Speed", "22.4", "u_per_s", 1468006},
    {"motion.saverJ5In", "20.47", "s", 1341522},
    {"motion.saverJ5Whoosh", "907.0", "u_per_s", 59441152},
    {"motion.saverJ6Speed", "12.9", "u_per_s", 845414},
    {"motion.saverJ6In", "34.60", "s", 2267546},
    {"motion.saverJ6Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverL1Speed", "15.1", "u_per_s", 989594},
    {"motion.saverL1In", "0.00", "s", 0},
    {"motion.saverL1Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverL2Speed", "-16.1", "u_per_s", -1055130},
    {"motion.saverL2In", "30.57", "s", 2003436},
    {"motion.saverL2Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverL3Speed", "-11.6", "u_per_s", -760218},
    {"motion.saverL3In", "6.59", "s", 431882},
    {"motion.saverL3Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverL4Speed", "18.3", "u_per_s", 1199309},
    {"motion.saverL4In", "15.85", "s", 1038746},
    {"motion.saverL4Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverL5Speed", "24.5", "u_per_s", 1605632},
    {"motion.saverL5In", "12.63", "s", 827720},
    {"motion.saverL5Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverM1Speed", "-28.4", "u_per_s", -1861222},
    {"motion.saverM1In", "0.00", "s", 0},
    {"motion.saverM1Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverM2Speed", "25.9", "u_per_s", 1697382},
    {"motion.saverM2In", "39.67", "s", 2599813},
    {"motion.saverM2Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverM3Speed", "-31.6", "u_per_s", -2070938},
    {"motion.saverM3In", "13.74", "s", 900465},
    {"motion.saverM3Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverM4Speed", "29.1", "u_per_s", 1907098},
    {"motion.saverM4In", "29.05", "s", 1903821},
    {"motion.saverM4Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverM5Speed", "-17.3", "u_per_s", -1133773},
    {"motion.saverM5In", "18.00", "s", 1179648},
    {"motion.saverM5Whoosh", "907.0", "u_per_s", 59441152},
    {"motion.saverM6Speed", "-22.1", "u_per_s", -1448346},
    {"motion.saverM6In", "49.91", "s", 3270902},
    {"motion.saverM6Whoosh", "1134.0", "u_per_s", 74317824},
    {"motion.saverN1Speed", "-27.7", "u_per_s", -1815347},
    {"motion.saverN1In", "17.28", "s", 1132462},
    {"motion.saverN1Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverN2Speed", "24.9", "u_per_s", 1631846},
    {"motion.saverN2In", "10.22", "s", 669778},
    {"motion.saverN2Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverN3Speed", "-18.3", "u_per_s", -1199309},
    {"motion.saverN3In", "15.17", "s", 994181},
    {"motion.saverN3Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverN4Speed", "21.7", "u_per_s", 1422131},
    {"motion.saverN4In", "19.48", "s", 1276641},
    {"motion.saverN4Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverN5Speed", "29.4", "u_per_s", 1926758},
    {"motion.saverN5In", "0.00", "s", 0},
    {"motion.saverN5Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverN6Speed", "-35.8", "u_per_s", -2346189},
    {"motion.saverN6In", "0.00", "s", 0},
    {"motion.saverN6Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverQ1Speed", "-31.9", "u_per_s", -2090598},
    {"motion.saverQ1In", "17.87", "s", 1171128},
    {"motion.saverQ1Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverQ2Speed", "-24.2", "u_per_s", -1585971},
    {"motion.saverQ2In", "19.32", "s", 1266156},
    {"motion.saverQ2Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverQ3Speed", "22.9", "u_per_s", 1500774},
    {"motion.saverQ3In", "31.43", "s", 2059796},
    {"motion.saverQ3Whoosh", "907.0", "u_per_s", 59441152},
    {"motion.saverQ4Speed", "14.6", "u_per_s", 956826},
    {"motion.saverQ4In", "21.00", "s", 1376256},
    {"motion.saverQ4Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverQ5Speed", "-32.7", "u_per_s", -2143027},
    {"motion.saverQ5In", "0.00", "s", 0},
    {"motion.saverQ5Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverQ6Speed", "31.5", "u_per_s", 2064384},
    {"motion.saverQ6In", "0.00", "s", 0},
    {"motion.saverQ6Whoosh", "580.0", "u_per_s", 38010880},
    {"motion.saverQ7Speed", "26.1", "u_per_s", 1710490},
    {"motion.saverQ7In", "58.00", "s", 3801088},
    {"motion.saverQ7Whoosh", "725.0", "u_per_s", 47513600},
    {"motion.saverALength", "75.65", "s", 4957798},
    {"motion.saverBLength", "73.78", "s", 4835246},
    {"motion.saverDLength", "65.98", "s", 4324065},
    {"motion.saverELength", "82.97", "s", 5437522},
    {"motion.saverFLength", "66.07", "s", 4329964},
    {"motion.saverHLength", "66.37", "s", 4349624},
    {"motion.saverSLength", "64.8", "s", 4246733},
    {"motion.saverKLength", "83.4", "s", 5465702},
    {"motion.saverPLength", "66.1", "s", 4331930},
    {"motion.saverRLength", "49.2", "s", 3224371},
    {"motion.saverJLength", "66.30", "s", 4345037},
    {"motion.saverLLength", "53.24", "s", 3489137},
    {"motion.saverMLength", "74.37", "s", 4873912},
    {"motion.saverNLength", "61.31", "s", 4018012},
    {"motion.saverQLength", "82.45", "s", 5403443},
    {"motion.saverPairBudget", "2.0", "s", 131072},
    {"motion.saverPass", "1.0", "s", 65536},
    {"motion.saverTileTouch", "1.5", "s", 98304},
    {"motion.saverOpenHold", "1.0", "s", 65536},
    {"saverD1Join", "593.5", "u", 38895616},
    {"saverB4Period", "481.2", "u", 31535923},
    {"saverS4Period", "1085.7", "u", 71152435},
    {"saverE2Period", "1181.7", "u", 77443891},
    {"saverF1Gap", "280.0", "u", 18350080},
    {"saverF2Gap", "236.0", "u", 15466496},
    {"saverK2Split", "73.3", "u", 4803789},
    {"saverK2Gap", "73.3", "u", 4803789},
    {"saverP2Split", "380.0", "u", 24903680},
    {"saverP2Gap", "380.0", "u", 24903680},
    {"saverH6Split", "213.3", "u", 13978829},
    {"saverH6Gap", "213.3", "u", 13978829},
    {"saverB3Split", "12.7", "u", 832307},
    {"saverB3Gap", "10.6", "u", 694682},
    {"saverD3Split", "231.3", "u", 15158477},
    {"saverD3Gap", "231.3", "u", 15158477},
    {"saverF5Split", "230.7", "u", 15119155},
    {"saverF5Gap", "230.7", "u", 15119155},
    {"saverE3Gap", "264", "u", 17301504},
    {"saverA3Split", "40.8", "u", 2673869},
    {"saverA3Gap", "60.7", "u", 3978035},
    {"saverA2Gap", "92.4", "u", 6055526},
    {"saverCrossGap", "2.6", "u", 170394},
    {"saverSlotGap", "1.4", "u", 91750},
    {"saverFitReach", "2.0", "u", 131072},
    {"saverTouch", "2.7", "u", 176947},
    {"saverTileTouch", "2.7", "u", 176947},
    {"saverPackGap", "0.25", "u", 16384},
    {"saverF1Trail", "-886.3", "u", -58084557},
    {"saverF2Trail", "690.4", "u", 45246054},
    {"motion.saverWhoosh", "285", "ms", 18677760},
    {"motion.saverGapMin", "180", "ms", 11796480},
    {"motion.saverGapMax", "1340", "ms", 87818240},
    {"motion.saverGapMode", "600", "ms", 39321600},
    {"motion.saverE1Entry", "420", "ms", 27525120},
    {"saverE1Shift", "54.7", "u", 3584819},
    {"motion.saverE1Fade", "425", "ms", 27852800},
    {"motion.saverA1Entry", "400", "ms", 26214400},
    {"saverA1Shift", "88.5", "u", 5799936},
    {"motion.saverF1Entry", "245", "ms", 16056320},
    {"saverF1Shift", "199.7", "u", 13087539},
    {"motion.saverF2Entry", "245", "ms", 16056320},
    {"saverF2Shift", "268.3", "u", 17583309},
    {"motion.saverK1Entry", "290", "ms", 19005440},
    {"saverK1Shift", "58.4", "u", 3827302},
    {"motion.saverK1Fade", "300", "ms", 19660800},
    {"motion.saverP1Entry", "232", "ms", 15204352},
    {"saverP1Shift", "58.0", "u", 3801088},
    {"motion.saverP1Fade", "230", "ms", 15073280},
    {"motion.saverR1Entry", "284", "ms", 18612224},
    {"saverR1Shift", "19.1", "u", 1251738},
    {"motion.saverH1Entry", "250", "ms", 16384000},
    {"saverH1Shift", "82.0", "u", 5373952},
    {"saverH1Roll", "175.8", "u", 11521229},
    {"motion.saverH1Fade", "270", "ms", 17694720},
    {"motion.saverFFade", "250", "ms", 16384000},
    {"motion.saverNpHold", "5468", "ms", 358350848},
    {"motion.saverNpBlackMin", "270", "ms", 17694720},
    {"motion.saverNpBlackMax", "1050", "ms", 68812800},
    {"motion.saverFade", "300", "ms", 19660800},
    {"motion.saverFadeRings", "230", "ms", 15073280},
    {"motion.saverZoom", "1.264", "ratio", 82838},
    {"motion.saverFadeForm", "staged", "mode", 0},
    {"motion.saverKeyWindow", "1500", "ms", 98304000},
    {"motion.npWakeZoom", "zoom", "mode", 0},
    {"motion.npWake", "410", "ms", 26869760},
    {"motion.npWakeScale", "1.448", "ratio", 94896},
    {"motion.npWakeTitleScale", "1.576", "ratio", 103285},
    {"motion.npWakeContentDelay", "49", "ms", 3211264},
    {"motion.npWakeLinesDelay", "32", "ms", 2097152},
    {"motion.npWakeContent", "310", "ms", 20316160},
    {"motion.npWakeNextDelay", "100", "ms", 6553600},
    {"motion.npWakeNext", "310", "ms", 20316160},
    {"motion.npWakeBackDelay", "86", "ms", 5636096},
    {"motion.npWakeBack", "174", "ms", 11403264},
    {"motion.npWakeRingsDelay", "77", "ms", 5046272},
    {"motion.npWakeRings", "84", "ms", 5505024},
    {"motion.npWakeLight", "75", "ms", 4915200},
    {"npWakeTitleX", "64.9", "u", 4253286},
    {"npWakeTitleDrop", "107", "u", 7012352},
    {"motion.npZoomLead", "17", "ms", 1114112},
    {"npWakePageDrop", "24", "u", 1572864},
    {"npWakeBackX", "140", "u", 9175040},
    {"npWakeBackY", "278", "u", 18219008},
    {"npT16PageDrop", "69", "u", 4521984},
    {"npT16BackX", "155", "u", 10158080},
    {"npT16BackY", "278", "u", 18219008},
    {"motion.npT16PageZoom", "1.293", "ratio", 84738},
    {"motion.npT16PageLead", "8", "ms", 524288},
    {"saver.aheadMs", "9.6", "ms", 629146},
    {"saverA1Across", "97.5", "u", 6389760},
    {"saverA2Across", "125.4", "u", 8218214},
    {"saverA3Across", "140.1", "u", 9181594},
    {"saverA4Across", "153.4", "u", 10053222},
    {"saverA5Across", "-86.7", "u", -5681971},
    {"saverA6Across", "-24.4", "u", -1599078},
    {"saverA7Across", "-62.7", "u", -4109107},
    {"saverA8Across", "187.4", "u", 12281446},
    {"saverB1Across", "159.5", "u", 10452992},
    {"saverB2Across", "42.1", "u", 2759066},
    {"saverB3Across", "12.8", "u", 838861},
    {"saverB4Across", "-90.5", "u", -5931008},
    {"saverB5Across", "0.1", "u", 6554},
    {"saverB6Across", "-120.7", "u", -7910195},
    {"saverB7Across", "168.1", "u", 11016602},
    {"saverD1Across", "86.1", "u", 5642650},
    {"saverD2Across", "-25.9", "u", -1697382},
    {"saverD3Across", "-12.5", "u", -819200},
    {"saverD4Across", "-53.3", "u", -3493069},
    {"saverD5Across", "188.8", "u", 12373197},
    {"saverD6Across", "156.1", "u", 10230170},
    {"saverE1Across", "231.3", "u", 15158477},
    {"saverE2Across", "259.3", "u", 16993485},
    {"saverE3Across", "81", "u", 5308416},
    {"saverE5Across", "67.9", "u", 4449894},
    {"saverF1Across", "-30.1", "u", -1972634},
    {"saverF2Across", "35.1", "u", 2300314},
    {"saverF3Across", "154.8", "u", 10144973},
    {"saverF4Across", "118.1", "u", 7739802},
    {"saverF5Across", "50.3", "u", 3296461},
    {"saverH1Across", "243", "u", 15925248},
    {"saverH3Across", "36", "u", 2359296},
    {"saverH4Across", "240.0", "u", 15728640},
    {"saverH5Across", "210.7", "u", 13808435},
    {"saverH6Across", "241.3", "u", 15813837},
    {"saverH7Across", "134", "u", 8781824},
    {"saverH8Across", "147.3", "u", 9653453},
    {"saverS1Across", "2", "u", 131072},
    {"saverS2Across", "30", "u", 1966080},
    {"saverS3Across", "226.3", "u", 14830797},
    {"saverS4Across", "287.3", "u", 18828493},
    {"saverS5Across", "34", "u", 2228224},
    {"saverS6Across", "200.0", "u", 13107200},
    {"saverS7Across", "228.6", "u", 14981530},
    {"saverK1Across", "233.3", "u", 15289549},
    {"saverK2Across", "240.7", "u", 15774515},
    {"saverK3Across", "212.4", "u", 13919846},
    {"saverK4Across", "220.0", "u", 14417920},
    {"saverK5Across", "50.7", "u", 3322675},
    {"saverK6Across", "140.0", "u", 9175040},
    {"saverP1Across", "175.3", "u", 11488461},
    {"saverP2Across", "165.3", "u", 10833101},
    {"saverP3Across", "150.7", "u", 9876275},
    {"saverP4Across", "108.0", "u", 7077888},
    {"saverP5Across", "30.7", "u", 2011955},
    {"saverR1Across", "162.9", "u", 10675814},
    {"saverR2Across", "200.0", "u", 13107200},
    {"saverR3Across", "254.0", "u", 16646144},
    {"saverR4Across", "377.7", "u", 24752947},
    {"saverJ1Across", "159.7", "u", 10466099},
    {"saverJ2Across", "37.5", "u", 2457600},
    {"saverJ3Across", "-7.5", "u", -491520},
    {"saverJ4Across", "-73.6", "u", -4823450},
    {"saverJ5Across", "8.5", "u", 557056},
    {"saverJ6Across", "118.1", "u", 7739802},
    {"saverL1Across", "71.3", "u", 4672717},
    {"saverL2Across", "100.4", "u", 6579814},
    {"saverL3Across", "-28.0", "u", -1835008},
    {"saverL4Across", "-43.9", "u", -2877030},
    {"saverL5Across", "118.1", "u", 7739802},
    {"saverM1Across", "205.0", "u", 13434880},
    {"saverM2Across", "234.3", "u", 15355085},
    {"saverM3Across", "301.8", "u", 19778765},
    {"saverM4Across", "105.7", "u", 6927155},
    {"saverM5Across", "89.8", "u", 5885133},
    {"saverM6Across", "89.8", "u", 5885133},
    {"saverN1Across", "231.3", "u", 15158477},
    {"saverN2Across", "260.6", "u", 17078682},
    {"saverN3Across", "276.5", "u", 18120704},
    {"saverN4Across", "78.8", "u", 5164237},
    {"saverN5Across", "2.0", "u", 131072},
    {"saverN6Across", "31.3", "u", 2051277},
    {"saverQ1Across", "303.3", "u", 19877069},
    {"saverQ2Across", "106.4", "u", 6973030},
    {"saverQ3Across", "77.1", "u", 5052826},
    {"saverQ4Across", "204.0", "u", 13369344},
    {"saverQ5Across", "2.0", "u", 131072},
    {"saverQ6Across", "31.3", "u", 2051277},
    {"saverQ7Across", "204.0", "u", 13369344},
    {"motion.backdropFade", "2000", "ms", 131072000},
    {"motion.lockCommit", "510", "ms", 33423360},
    {"motion.lockSliverDelay", "232", "ms", 15204352},
    {"motion.lockSliver", "270", "ms", 17694720},
    {"motion.lockSliverAlpha", "0.08", "alpha", 5243},
    {"motion.decel.x1", "0.1", "ratio", 6554},
    {"motion.decel.y1", "0.9", "ratio", 58982},
    {"motion.decel.x2", "0.2", "ratio", 13107},
    {"motion.decel.y2", "1.0", "ratio", 65536},
    {"motion.strip.x1", "0.2", "ratio", 13107},
    {"motion.strip.y1", "0.8", "ratio", 52429},
    {"motion.strip.x2", "0.2", "ratio", 13107},
    {"motion.strip.y2", "1", "ratio", 65536},
    {"input.keyHoldMs", "400", "ms", 26214400},
    {"input.volumeHoldMs", "400", "ms", 26214400},
    {"input.volumeRepeatMs", "100", "ms", 6553600},
    {"input.padHoldMs", "300", "ms", 19660800},
    {"input.padRepeatMs", "80", "ms", 5242880},
    {"input.remoteDoubleMs", "350", "ms", 22937600},
    {"input.remoteHoldMs", "500", "ms", 32768000},
    {"input.knobDoubleMs", "350", "ms", 22937600},
    {"input.knobHoldMs", "500", "ms", 32768000},
    {"input.knobHoldLongMs", "2000", "ms", 131072000},
    {"input.modeExitHoldMs", "2000", "ms", 131072000},
    {"input.searchDebounceMs", "150", "ms", 9830400},
    {"input.saverWakeEatMs", "66", "ms", 4325376},
    {"power.screenOffDefaultS", "300", "s", 19660800},
    {"history.rows", "100", "count", 6553600},
    {"history.tableCap", "2000", "count", 131072000},
    {"quickplay.tiles", "8", "count", 524288},
    {"bt.pairingS", "120", "s", 7864320},
    {"bt.discoverS", "120", "s", 7864320},
    {"btNameDrop", "16", "u", 1048576},
    {"btStateDrop", "36", "u", 2359296},
    {"btRowDrop", "60", "u", 3932160},
    {"btRingDrop", "90", "u", 5898240},
    {"eq.preampMin", "-24", "db", -1572864},
    {"eq.preampMax", "0", "db", 0},
    {"eq.gainMin", "-24", "db", -1572864},
    {"eq.gainMax", "12", "db", 786432},
    {"eq.qMin", "0.1", "ratio", 6554},
    {"eq.qMax", "10", "ratio", 655360},
    {"eq.freqMin", "20", "hz", 1310720},
    {"eq.freqMax", "20000", "hz", 1310720000},
    {"eq.freqPoints", "61", "count", 3997696},
    {"eq.bands", "10", "count", 655360},
    {"eq.profilesMax", "200", "count", 13107200},
    {"eq.importsMax", "200", "count", 13107200},
    {"settings.backupsMax", "200", "count", 13107200},
    {"settings.backupMaxKib", "2048", "kib", 134217728},
    {"eq.fileMaxKib", "64", "kib", 4194304},
    {"eq.importMs", "2500", "ms", 163840000},
    {"volume.stepDefault", "5", "pct", 327680},
    {"settings.volumeSteps", "1,2,5,10", "pct", 0},
    {"settings.saverSteps", "0,10,15,30,60,120,300", "s", 0},
    {"settings.screenOffSteps", "0,10,30,60,120,300,600,1800", "s", 0},
    {"settings.sleepSteps", "0,15,30,45,60,90,120", "min", 0},
    {"settings.idleSteps", "0,5,10,30,60", "min", 0},
    {"settings.saverStart", "10", "s", 655360},
    {"settings.npReturn", "20", "s", 1310720},
    {"settings.screenOffDefault", "300", "s", 19660800},
    {"settings.idleDefault", "30", "min", 1966080},
    {"settings.writeDelay", "500", "ms", 32768000},
    {"settings.yearMin", "2000", "year", 131072000},
    {"settings.yearMax", "2099", "year", 137560064},
    {"settings.clockYearMin", "2025", "year", 132710400},
    {"update.batteryMin", "30", "pct", 1966080},
    {"volume.percentDbDivisor", "60", "db", 3932160},
    {"settings.filterCount", "8", "count", 524288},
    {"settings.balanceMax", "10", "db", 655360},
    {"settings.balanceStep", "0.5", "db", 32768},
    {"settings.maxVolumeSteps", "50,55,60,65,70,75,80,85,90,95,100", "pct", 0},
    {"settings.maxVolumeDefault", "100", "pct", 6553600},
    {"settings.powerOnSteps", "0,10,15,20,25,30,35,40,45,50,55,60,65,70,75,80,85,90,95,100", "pct", 0},
    {"settings.crossfadeSteps", "0,1,2,3,5", "s", 0},
    {"settings.crossfadeDefault", "0", "s", 0},
    {"settings.brightnessSteps", "10,15,20,25,30,35,40,45,50,55,60,65,70,75,80,85,90,95,100", "pct", 0},
    {"settings.brightnessDefault", "55", "pct", 3604480},
    {"homeRingX", "50", "u", 3276800},
    {"homeRingY", "42.9", "u", 2811494},
    {"homeRingSize", "28.6", "u", 1874330},
    {"homeRingStroke", "3", "u", 196608},
    {"homeRingHitBottom", "64", "u", 4194304},
    {"homeRingHalo", "5.5", "u", 360448},
    {"homeRingHaloSpread", "5", "u", 327680},
    {"homeRingHaloAlpha", "0.85", "alpha", 55706},
    {"npSeekBandX0", "8", "u", 524288},
    {"npSeekBandX1", "100", "u", 6553600},
    {"npSeekBandBottom", "219.8", "u", 14404813},
    {"npMarkHit", "54", "u", 3538944},
    {"npLyricPitch", "31.2", "u", 2044723},
    {"npLyricBottom", "256", "u", 16777216},
    {"lockLyricBaseline", "224", "u", 14680064},
    {"wifi.levelHigh", "-60", "dbm", -3932160},
    {"wifi.levelMid", "-70", "dbm", -4587520},
    {"gesture.swipe", "45", "u", 2949120},
    {"gesture.edge", "16", "u", 1048576},
    {"gesture.edgeRight", "22", "u", 1441792},
    {"gesture.bottom", "14", "u", 917504},
    {"homeWatermarkGap", "36", "u", 2359296},
    {"navH", "36", "u", 2359296},
    {"navGlyph", "16", "u", 1048576},
    {"adjustExit", "54", "u", 3538944},
    {"adjustColumn", "47", "u", 3080192},
    {"adjustNumberDrop", "0.35", "ratio", 22938},
    {"backdrop.coverSigma", "6", "u", 393216},
    {"backdrop.coverGrid", "0.25", "ratio", 16384},
    {"npTimePairGap", "2", "u", 131072},
    {"homeMenuXLand", "0", "u", 0},
    {"homePitchLand", "0", "u", 0},
    {"homeFirstBaselineLand", "0", "u", 0},
    {"qpEdgeLand", "0", "u", 0},
    {"qpTileLand", "0", "u", 0},
    {"qpWLand", "0", "u", 0},
    {"gridXLand", "0", "u", 0},
    {"gridTileLand", "0", "u", 0},
    {"gridGapLand", "0", "u", 0},
    {"gridColsLand", "0", "count", 0},
    {"tileCellHLand", "0", "u", 0},
    {"jumpColsLand", "0", "count", 0},
    {"jumpGapLand", "0", "u", 0},
    {"jumpLeftLand", "0", "u", 0},
    {"jumpPitchLand", "0", "u", 0},
    {"jumpTopLand", "0", "u", 0},
    {"detailNameWLand", "0", "u", 0},
    {"detailRingTopLand", "0", "u", 0},
    {"detailListXLand", "0", "u", 0},
    {"detailLabelXLand", "0", "u", 0},
    {"detailLabelBaselineLand", "0", "u", 0},
    {"detailRowsTopLand", "0", "u", 0},
    {"albumArtTopLand", "0", "u", 0},
    {"albumTextXLand", "0", "u", 0},
    {"albumArtistBaselineLand", "0", "u", 0},
    {"albumTitleBaselineLand", "0", "u", 0},
    {"albumRowsXLand", "0", "u", 0},
    {"albumRowsTopLand", "0", "u", 0},
    {"npArtLand", "0", "u", 0},
    {"npArtXLand", "0", "u", 0},
    {"npArtTopLand", "0", "u", 0},
    {"npProgressYLand", "0", "u", 0},
    {"npTimeBaselineLand", "0", "u", 0},
    {"npTextXLand", "0", "u", 0},
    {"npArtistYLand", "0", "u", 0},
    {"npAlbumYLand", "0", "u", 0},
    {"npTitleYLand", "0", "u", 0},
    {"npNextBaselineLand", "0", "u", 0},
    {"npNextIndentLand", "0", "u", 0},
    {"npNextLinePitchLand", "0", "u", 0},
    {"npNextCountLand", "0", "count", 0},
    {"npRingYLand", "0", "u", 0},
    {"npRingCx0Land", "0", "u", 0},
    {"npRingCx1Land", "0", "u", 0},
    {"npRingCx2Land", "0", "u", 0},
    {"npLyricTopLand", "0", "u", 0},
    {"npLyricBottomLand", "0", "u", 0},
    {"vol.ringYLand", "0", "u", 0},
    {"vol.minusYLand", "0", "u", 0},
    {"homeWatermarkBaselineLand", "0", "u", 0},
    {"npFromBaselineLand", "0", "u", 0},
    {"npSeekBandX0Land", "0", "u", 0},
    {"npSeekBandX1Land", "0", "u", 0},
    {"npSeekBandBottomLand", "0", "u", 0},
};
inline constexpr int kTokenCount = 1981;

inline constexpr int32_t u = (int32_t)kTokens[0].num;
inline constexpr int32_t canvasW = (int32_t)kTokens[1].num;
inline constexpr int32_t canvasH = (int32_t)kTokens[2].num;
inline constexpr int32_t minTextPx = (int32_t)kTokens[3].num;
inline constexpr int32_t minStemPx = (int32_t)kTokens[4].num;
inline constexpr int32_t textCoverGamma = (int32_t)kTokens[5].num;
inline constexpr int32_t fontHanEm = (int32_t)kTokens[6].num;
inline constexpr int32_t fontHanRise = (int32_t)kTokens[7].num;
inline constexpr int32_t fontHanMinPx = (int32_t)kTokens[8].num;
inline constexpr int32_t formLand = (int32_t)kTokens[9].num;
inline constexpr int32_t saverCjkEm = (int32_t)kTokens[10].num;
inline constexpr int32_t saverCjkRise = (int32_t)kTokens[11].num;
inline constexpr int32_t saverHalfRise = (int32_t)kTokens[12].num;
inline constexpr int32_t saverHangulEm = (int32_t)kTokens[13].num;
inline constexpr int32_t saverHangulRise = (int32_t)kTokens[14].num;
inline constexpr int32_t capHeight = (int32_t)kTokens[15].num;
inline constexpr int32_t xHeight = (int32_t)kTokens[16].num;
inline constexpr int32_t markClearPx = (int32_t)kTokens[17].num;
inline constexpr int32_t tracking = (int32_t)kTokens[18].num;
inline constexpr int32_t trackingHeader = (int32_t)kTokens[19].num;
inline constexpr int32_t type_hubHeader_size = (int32_t)kTokens[20].num;
inline constexpr const char* type_hubHeader_style = kTokens[21].value;
inline constexpr const char* type_hubHeader_case = kTokens[22].value;
inline constexpr int32_t type_hubHeader_alpha = (int32_t)kTokens[23].num;
inline constexpr int32_t type_pageHeader_size = (int32_t)kTokens[24].num;
inline constexpr const char* type_pageHeader_style = kTokens[25].value;
inline constexpr const char* type_pageHeader_case = kTokens[26].value;
inline constexpr int32_t type_pageHeader_alpha = (int32_t)kTokens[27].num;
inline constexpr int32_t type_albumHeader_size = (int32_t)kTokens[28].num;
inline constexpr const char* type_albumHeader_style = kTokens[29].value;
inline constexpr const char* type_albumHeader_case = kTokens[30].value;
inline constexpr int32_t type_albumHeader_alpha = (int32_t)kTokens[31].num;
inline constexpr int32_t type_homeItem_size = (int32_t)kTokens[32].num;
inline constexpr const char* type_homeItem_style = kTokens[33].value;
inline constexpr const char* type_homeItem_case = kTokens[34].value;
inline constexpr int32_t type_homeItem_alpha = (int32_t)kTokens[35].num;
inline constexpr int32_t type_homeItem_alphaDim = (int32_t)kTokens[36].num;
inline constexpr int32_t type_homeSubtitle_size = (int32_t)kTokens[37].num;
inline constexpr const char* type_homeSubtitle_style = kTokens[38].value;
inline constexpr const char* type_homeSubtitle_case = kTokens[39].value;
inline constexpr int32_t type_homeSubtitle_alpha = (int32_t)kTokens[40].num;
inline constexpr int32_t type_quickplayHeader_size = (int32_t)kTokens[41].num;
inline constexpr const char* type_quickplayHeader_style = kTokens[42].value;
inline constexpr const char* type_quickplayHeader_case = kTokens[43].value;
inline constexpr int32_t type_quickplayHeader_alpha = (int32_t)kTokens[44].num;
inline constexpr int32_t type_quickplayHint_size = (int32_t)kTokens[45].num;
inline constexpr const char* type_quickplayHint_style = kTokens[46].value;
inline constexpr const char* type_quickplayHint_case = kTokens[47].value;
inline constexpr int32_t type_quickplayHint_alpha = (int32_t)kTokens[48].num;
inline constexpr int32_t type_qpHint_size = (int32_t)kTokens[49].num;
inline constexpr const char* type_qpHint_style = kTokens[50].value;
inline constexpr const char* type_qpHint_case = kTokens[51].value;
inline constexpr int32_t type_qpHint_alpha = (int32_t)kTokens[52].num;
inline constexpr int32_t type_pivotActive_size = (int32_t)kTokens[53].num;
inline constexpr const char* type_pivotActive_style = kTokens[54].value;
inline constexpr const char* type_pivotActive_case = kTokens[55].value;
inline constexpr int32_t type_pivotActive_alpha = (int32_t)kTokens[56].num;
inline constexpr int32_t type_pivotInactive_size = (int32_t)kTokens[57].num;
inline constexpr const char* type_pivotInactive_style = kTokens[58].value;
inline constexpr const char* type_pivotInactive_case = kTokens[59].value;
inline constexpr int32_t type_pivotInactive_alpha = (int32_t)kTokens[60].num;
inline constexpr int32_t type_sectionLabel_size = (int32_t)kTokens[61].num;
inline constexpr const char* type_sectionLabel_style = kTokens[62].value;
inline constexpr const char* type_sectionLabel_case = kTokens[63].value;
inline constexpr int32_t type_sectionLabel_alpha = (int32_t)kTokens[64].num;
inline constexpr int32_t type_listPrimary_size = (int32_t)kTokens[65].num;
inline constexpr const char* type_listPrimary_style = kTokens[66].value;
inline constexpr const char* type_listPrimary_case = kTokens[67].value;
inline constexpr int32_t type_listPrimary_alpha = (int32_t)kTokens[68].num;
inline constexpr int32_t type_listPrimary_alphaDim = (int32_t)kTokens[69].num;
inline constexpr int32_t type_listPlaylist_size = (int32_t)kTokens[70].num;
inline constexpr const char* type_listPlaylist_style = kTokens[71].value;
inline constexpr const char* type_listPlaylist_case = kTokens[72].value;
inline constexpr int32_t type_listPlaylist_alpha = (int32_t)kTokens[73].num;
inline constexpr int32_t type_listPlaylist_alphaDim = (int32_t)kTokens[74].num;
inline constexpr int32_t type_listSecondary_size = (int32_t)kTokens[75].num;
inline constexpr const char* type_listSecondary_style = kTokens[76].value;
inline constexpr const char* type_listSecondary_case = kTokens[77].value;
inline constexpr int32_t type_listSecondary_alpha = (int32_t)kTokens[78].num;
inline constexpr int32_t type_listCount_size = (int32_t)kTokens[79].num;
inline constexpr const char* type_listCount_style = kTokens[80].value;
inline constexpr const char* type_listCount_case = kTokens[81].value;
inline constexpr int32_t type_listCount_alpha = (int32_t)kTokens[82].num;
inline constexpr int32_t type_listCollection_size = (int32_t)kTokens[83].num;
inline constexpr const char* type_listCollection_style = kTokens[84].value;
inline constexpr const char* type_listCollection_case = kTokens[85].value;
inline constexpr int32_t type_listCollection_alpha = (int32_t)kTokens[86].num;
inline constexpr int32_t type_listCollectionCount_size = (int32_t)kTokens[87].num;
inline constexpr const char* type_listCollectionCount_style = kTokens[88].value;
inline constexpr const char* type_listCollectionCount_case = kTokens[89].value;
inline constexpr int32_t type_listCollectionCount_alpha = (int32_t)kTokens[90].num;
inline constexpr int32_t type_listLibSecondary_size = (int32_t)kTokens[91].num;
inline constexpr const char* type_listLibSecondary_style = kTokens[92].value;
inline constexpr const char* type_listLibSecondary_case = kTokens[93].value;
inline constexpr int32_t type_listLibSecondary_alpha = (int32_t)kTokens[94].num;
inline constexpr int32_t type_listSong_size = (int32_t)kTokens[95].num;
inline constexpr const char* type_listSong_style = kTokens[96].value;
inline constexpr const char* type_listSong_case = kTokens[97].value;
inline constexpr int32_t type_listSong_alpha = (int32_t)kTokens[98].num;
inline constexpr int32_t type_listSongSub_size = (int32_t)kTokens[99].num;
inline constexpr const char* type_listSongSub_style = kTokens[100].value;
inline constexpr const char* type_listSongSub_case = kTokens[101].value;
inline constexpr int32_t type_listSongSub_alpha = (int32_t)kTokens[102].num;
inline constexpr int32_t type_detailName_size = (int32_t)kTokens[103].num;
inline constexpr const char* type_detailName_style = kTokens[104].value;
inline constexpr const char* type_detailName_case = kTokens[105].value;
inline constexpr int32_t type_detailName_alpha = (int32_t)kTokens[106].num;
inline constexpr int32_t type_detailLabel_size = (int32_t)kTokens[107].num;
inline constexpr const char* type_detailLabel_style = kTokens[108].value;
inline constexpr const char* type_detailLabel_case = kTokens[109].value;
inline constexpr int32_t type_detailLabel_alpha = (int32_t)kTokens[110].num;
inline constexpr int32_t type_detailTitle_size = (int32_t)kTokens[111].num;
inline constexpr const char* type_detailTitle_style = kTokens[112].value;
inline constexpr const char* type_detailTitle_case = kTokens[113].value;
inline constexpr int32_t type_detailTitle_alpha = (int32_t)kTokens[114].num;
inline constexpr int32_t type_detailSub_size = (int32_t)kTokens[115].num;
inline constexpr const char* type_detailSub_style = kTokens[116].value;
inline constexpr const char* type_detailSub_case = kTokens[117].value;
inline constexpr int32_t type_detailSub_alpha = (int32_t)kTokens[118].num;
inline constexpr int32_t type_gridCaption_size = (int32_t)kTokens[119].num;
inline constexpr const char* type_gridCaption_style = kTokens[120].value;
inline constexpr const char* type_gridCaption_case = kTokens[121].value;
inline constexpr int32_t type_gridCaption_alpha = (int32_t)kTokens[122].num;
inline constexpr int32_t type_gridCaption_alphaName = (int32_t)kTokens[123].num;
inline constexpr int32_t type_letterGlyph_size = (int32_t)kTokens[124].num;
inline constexpr const char* type_letterGlyph_style = kTokens[125].value;
inline constexpr const char* type_letterGlyph_case = kTokens[126].value;
inline constexpr int32_t type_letterGlyph_alpha = (int32_t)kTokens[127].num;
inline constexpr int32_t type_boxCaption_size = (int32_t)kTokens[128].num;
inline constexpr const char* type_boxCaption_style = kTokens[129].value;
inline constexpr const char* type_boxCaption_case = kTokens[130].value;
inline constexpr int32_t type_boxCaption_alpha = (int32_t)kTokens[131].num;
inline constexpr int32_t type_boxCaptionLib_size = (int32_t)kTokens[132].num;
inline constexpr const char* type_boxCaptionLib_style = kTokens[133].value;
inline constexpr const char* type_boxCaptionLib_case = kTokens[134].value;
inline constexpr int32_t type_boxCaptionLib_alpha = (int32_t)kTokens[135].num;
inline constexpr int32_t type_settingsItem_size = (int32_t)kTokens[136].num;
inline constexpr const char* type_settingsItem_style = kTokens[137].value;
inline constexpr const char* type_settingsItem_case = kTokens[138].value;
inline constexpr int32_t type_settingsItem_alpha = (int32_t)kTokens[139].num;
inline constexpr int32_t type_settingsItem_alphaDim = (int32_t)kTokens[140].num;
inline constexpr int32_t type_albcolTitle_size = (int32_t)kTokens[141].num;
inline constexpr const char* type_albcolTitle_style = kTokens[142].value;
inline constexpr const char* type_albcolTitle_case = kTokens[143].value;
inline constexpr int32_t type_albcolTitle_alpha = (int32_t)kTokens[144].num;
inline constexpr int32_t type_albcolArtist_size = (int32_t)kTokens[145].num;
inline constexpr const char* type_albcolArtist_style = kTokens[146].value;
inline constexpr const char* type_albcolArtist_case = kTokens[147].value;
inline constexpr int32_t type_albcolArtist_alpha = (int32_t)kTokens[148].num;
inline constexpr int32_t type_settingsValue_size = (int32_t)kTokens[149].num;
inline constexpr const char* type_settingsValue_style = kTokens[150].value;
inline constexpr const char* type_settingsValue_case = kTokens[151].value;
inline constexpr int32_t type_settingsValue_alpha = (int32_t)kTokens[152].num;
inline constexpr int32_t type_settingsSub_size = (int32_t)kTokens[153].num;
inline constexpr const char* type_settingsSub_style = kTokens[154].value;
inline constexpr const char* type_settingsSub_case = kTokens[155].value;
inline constexpr int32_t type_settingsSub_alpha = (int32_t)kTokens[156].num;
inline constexpr int32_t type_settingsSub_alphaDim = (int32_t)kTokens[157].num;
inline constexpr int32_t type_npArtist_size = (int32_t)kTokens[158].num;
inline constexpr const char* type_npArtist_style = kTokens[159].value;
inline constexpr const char* type_npArtist_case = kTokens[160].value;
inline constexpr int32_t type_npArtist_alpha = (int32_t)kTokens[161].num;
inline constexpr int32_t type_npAlbum_size = (int32_t)kTokens[162].num;
inline constexpr const char* type_npAlbum_style = kTokens[163].value;
inline constexpr const char* type_npAlbum_case = kTokens[164].value;
inline constexpr int32_t type_npAlbum_alpha = (int32_t)kTokens[165].num;
inline constexpr int32_t type_npTitle_size = (int32_t)kTokens[166].num;
inline constexpr const char* type_npTitle_style = kTokens[167].value;
inline constexpr const char* type_npTitle_case = kTokens[168].value;
inline constexpr int32_t type_npTitle_alpha = (int32_t)kTokens[169].num;
inline constexpr int32_t type_npNext_size = (int32_t)kTokens[170].num;
inline constexpr const char* type_npNext_style = kTokens[171].value;
inline constexpr const char* type_npNext_case = kTokens[172].value;
inline constexpr int32_t type_npNext_alpha = (int32_t)kTokens[173].num;
inline constexpr int32_t type_npCount_size = (int32_t)kTokens[174].num;
inline constexpr const char* type_npCount_style = kTokens[175].value;
inline constexpr const char* type_npCount_case = kTokens[176].value;
inline constexpr int32_t type_npCount_alpha = (int32_t)kTokens[177].num;
inline constexpr int32_t type_time_size = (int32_t)kTokens[178].num;
inline constexpr const char* type_time_style = kTokens[179].value;
inline constexpr const char* type_time_case = kTokens[180].value;
inline constexpr int32_t type_time_alpha = (int32_t)kTokens[181].num;
inline constexpr int32_t type_npViewArtist_size = (int32_t)kTokens[182].num;
inline constexpr const char* type_npViewArtist_style = kTokens[183].value;
inline constexpr const char* type_npViewArtist_case = kTokens[184].value;
inline constexpr int32_t type_npViewArtist_alpha = (int32_t)kTokens[185].num;
inline constexpr int32_t type_npViewAlbum_size = (int32_t)kTokens[186].num;
inline constexpr const char* type_npViewAlbum_style = kTokens[187].value;
inline constexpr const char* type_npViewAlbum_case = kTokens[188].value;
inline constexpr int32_t type_npViewAlbum_alpha = (int32_t)kTokens[189].num;
inline constexpr int32_t type_npViewTitle_size = (int32_t)kTokens[190].num;
inline constexpr const char* type_npViewTitle_style = kTokens[191].value;
inline constexpr const char* type_npViewTitle_case = kTokens[192].value;
inline constexpr int32_t type_npViewTitle_alpha = (int32_t)kTokens[193].num;
inline constexpr int32_t type_npViewNext_size = (int32_t)kTokens[194].num;
inline constexpr const char* type_npViewNext_style = kTokens[195].value;
inline constexpr const char* type_npViewNext_case = kTokens[196].value;
inline constexpr int32_t type_npViewNext_alpha = (int32_t)kTokens[197].num;
inline constexpr int32_t type_npViewTime_size = (int32_t)kTokens[198].num;
inline constexpr const char* type_npViewTime_style = kTokens[199].value;
inline constexpr const char* type_npViewTime_case = kTokens[200].value;
inline constexpr int32_t type_npViewTime_alpha = (int32_t)kTokens[201].num;
inline constexpr int32_t type_overlayNumber_size = (int32_t)kTokens[202].num;
inline constexpr const char* type_overlayNumber_style = kTokens[203].value;
inline constexpr int32_t type_overlayNumber_alpha = (int32_t)kTokens[204].num;
inline constexpr int32_t type_overlayLabel_size = (int32_t)kTokens[205].num;
inline constexpr const char* type_overlayLabel_style = kTokens[206].value;
inline constexpr const char* type_overlayLabel_case = kTokens[207].value;
inline constexpr int32_t type_overlayLabel_alpha = (int32_t)kTokens[208].num;
inline constexpr int32_t type_jumpExit_size = (int32_t)kTokens[209].num;
inline constexpr const char* type_jumpExit_style = kTokens[210].value;
inline constexpr const char* type_jumpExit_case = kTokens[211].value;
inline constexpr int32_t type_jumpExit_alpha = (int32_t)kTokens[212].num;
inline constexpr int32_t type_jumpCell_size = (int32_t)kTokens[213].num;
inline constexpr const char* type_jumpCell_style = kTokens[214].value;
inline constexpr const char* type_jumpCell_case = kTokens[215].value;
inline constexpr int32_t type_jumpCell_alpha = (int32_t)kTokens[216].num;
inline constexpr int32_t type_toastArtist_size = (int32_t)kTokens[217].num;
inline constexpr const char* type_toastArtist_style = kTokens[218].value;
inline constexpr const char* type_toastArtist_case = kTokens[219].value;
inline constexpr int32_t type_toastArtist_alpha = (int32_t)kTokens[220].num;
inline constexpr int32_t type_toastTitle_size = (int32_t)kTokens[221].num;
inline constexpr const char* type_toastTitle_style = kTokens[222].value;
inline constexpr const char* type_toastTitle_case = kTokens[223].value;
inline constexpr int32_t type_toastTitle_alpha = (int32_t)kTokens[224].num;
inline constexpr int32_t type_toastLine_size = (int32_t)kTokens[225].num;
inline constexpr const char* type_toastLine_style = kTokens[226].value;
inline constexpr const char* type_toastLine_case = kTokens[227].value;
inline constexpr int32_t type_toastLine_alpha = (int32_t)kTokens[228].num;
inline constexpr int32_t type_volArtist_size = (int32_t)kTokens[229].num;
inline constexpr const char* type_volArtist_style = kTokens[230].value;
inline constexpr const char* type_volArtist_case = kTokens[231].value;
inline constexpr int32_t type_volArtist_alpha = (int32_t)kTokens[232].num;
inline constexpr int32_t type_volTitle_size = (int32_t)kTokens[233].num;
inline constexpr const char* type_volTitle_style = kTokens[234].value;
inline constexpr const char* type_volTitle_case = kTokens[235].value;
inline constexpr int32_t type_volTitle_alpha = (int32_t)kTokens[236].num;
inline constexpr int32_t type_volSeek_size = (int32_t)kTokens[237].num;
inline constexpr const char* type_volSeek_style = kTokens[238].value;
inline constexpr const char* type_volSeek_case = kTokens[239].value;
inline constexpr int32_t type_volSeek_alpha = (int32_t)kTokens[240].num;
inline constexpr int32_t type_saverClock_size = (int32_t)kTokens[241].num;
inline constexpr const char* type_saverClock_style = kTokens[242].value;
inline constexpr int32_t type_saverClock_alpha = (int32_t)kTokens[243].num;
inline constexpr int32_t type_saverFourth_size = (int32_t)kTokens[244].num;
inline constexpr const char* type_saverFourth_style = kTokens[245].value;
inline constexpr const char* type_saverFourth_case = kTokens[246].value;
inline constexpr int32_t type_saverFourth_alpha = (int32_t)kTokens[247].num;
inline constexpr int32_t type_lockTitle_size = (int32_t)kTokens[248].num;
inline constexpr const char* type_lockTitle_style = kTokens[249].value;
inline constexpr int32_t type_lockTitle_alpha = (int32_t)kTokens[250].num;
inline constexpr int32_t type_lockArtist_size = (int32_t)kTokens[251].num;
inline constexpr const char* type_lockArtist_style = kTokens[252].value;
inline constexpr int32_t type_lockArtist_alpha = (int32_t)kTokens[253].num;
inline constexpr int32_t type_lockAlbum_size = (int32_t)kTokens[254].num;
inline constexpr const char* type_lockAlbum_style = kTokens[255].value;
inline constexpr int32_t type_lockAlbum_alpha = (int32_t)kTokens[256].num;
inline constexpr int32_t type_dialogTitle_size = (int32_t)kTokens[257].num;
inline constexpr const char* type_dialogTitle_style = kTokens[258].value;
inline constexpr const char* type_dialogTitle_case = kTokens[259].value;
inline constexpr int32_t type_dialogTitle_alpha = (int32_t)kTokens[260].num;
inline constexpr int32_t type_dialogItem_size = (int32_t)kTokens[261].num;
inline constexpr const char* type_dialogItem_style = kTokens[262].value;
inline constexpr const char* type_dialogItem_case = kTokens[263].value;
inline constexpr int32_t type_dialogItem_alpha = (int32_t)kTokens[264].num;
inline constexpr int32_t type_dialogItem_alphaDim = (int32_t)kTokens[265].num;
inline constexpr int32_t type_watermark_size = (int32_t)kTokens[266].num;
inline constexpr const char* type_watermark_style = kTokens[267].value;
inline constexpr const char* type_watermark_case = kTokens[268].value;
inline constexpr int32_t type_watermark_alpha = (int32_t)kTokens[269].num;
inline constexpr uint32_t color_bg = (uint32_t)kTokens[270].num;
inline constexpr uint32_t key_layer = (uint32_t)kTokens[271].num;
inline constexpr uint32_t color_bgElevated = (uint32_t)kTokens[272].num;
inline constexpr uint32_t color_tile = (uint32_t)kTokens[273].num;
inline constexpr uint32_t color_tilePressed = (uint32_t)kTokens[274].num;
inline constexpr uint32_t color_border = (uint32_t)kTokens[275].num;
inline constexpr uint32_t color_pageHeader = (uint32_t)kTokens[276].num;
inline constexpr uint32_t color_pivotInactive = (uint32_t)kTokens[277].num;
inline constexpr int32_t alpha_full = (int32_t)kTokens[278].num;
inline constexpr int32_t alpha_high = (int32_t)kTokens[279].num;
inline constexpr int32_t alpha_mid = (int32_t)kTokens[280].num;
inline constexpr int32_t alpha_low = (int32_t)kTokens[281].num;
inline constexpr int32_t alpha_faint = (int32_t)kTokens[282].num;
inline constexpr int32_t scrim_sheet_alpha = (int32_t)kTokens[283].num;
inline constexpr int32_t scrim_overlay_alpha = (int32_t)kTokens[284].num;
inline constexpr uint32_t color_black = (uint32_t)kTokens[285].num;
inline constexpr int32_t dim_alpha = (int32_t)kTokens[286].num;
inline constexpr int32_t backdrop_stop0_pos = (int32_t)kTokens[287].num;
inline constexpr int32_t backdrop_stop0_alpha = (int32_t)kTokens[288].num;
inline constexpr int32_t backdrop_stop1_pos = (int32_t)kTokens[289].num;
inline constexpr int32_t backdrop_stop1_alpha = (int32_t)kTokens[290].num;
inline constexpr int32_t backdrop_stop2_pos = (int32_t)kTokens[291].num;
inline constexpr int32_t backdrop_stop2_alpha = (int32_t)kTokens[292].num;
inline constexpr int32_t pageSurface_alphaTop = (int32_t)kTokens[293].num;
inline constexpr int32_t accent_hueDefault = (int32_t)kTokens[294].num;
inline constexpr int32_t accent_hueStep = (int32_t)kTokens[295].num;
inline constexpr int32_t accent_hueCount = (int32_t)kTokens[296].num;
inline constexpr int32_t accent_value = (int32_t)kTokens[297].num;
inline constexpr int32_t accent_satMax = (int32_t)kTokens[298].num;
inline constexpr int32_t accent_satMin = (int32_t)kTokens[299].num;
inline constexpr int32_t accent_lumFloor = (int32_t)kTokens[300].num;
inline constexpr int32_t accent_brightSat = (int32_t)kTokens[301].num;
inline constexpr uint32_t accent_default = (uint32_t)kTokens[302].num;
inline constexpr uint32_t accent_brightDefault = (uint32_t)kTokens[303].num;
inline constexpr uint32_t accent_h0 = (uint32_t)kTokens[304].num;
inline constexpr uint32_t accent_h10 = (uint32_t)kTokens[305].num;
inline constexpr uint32_t accent_h20 = (uint32_t)kTokens[306].num;
inline constexpr uint32_t accent_h30 = (uint32_t)kTokens[307].num;
inline constexpr uint32_t accent_h40 = (uint32_t)kTokens[308].num;
inline constexpr uint32_t accent_h50 = (uint32_t)kTokens[309].num;
inline constexpr uint32_t accent_h60 = (uint32_t)kTokens[310].num;
inline constexpr uint32_t accent_h70 = (uint32_t)kTokens[311].num;
inline constexpr uint32_t accent_h80 = (uint32_t)kTokens[312].num;
inline constexpr uint32_t accent_h90 = (uint32_t)kTokens[313].num;
inline constexpr uint32_t accent_h100 = (uint32_t)kTokens[314].num;
inline constexpr uint32_t accent_h110 = (uint32_t)kTokens[315].num;
inline constexpr uint32_t accent_h120 = (uint32_t)kTokens[316].num;
inline constexpr uint32_t accent_h130 = (uint32_t)kTokens[317].num;
inline constexpr uint32_t accent_h140 = (uint32_t)kTokens[318].num;
inline constexpr uint32_t accent_h150 = (uint32_t)kTokens[319].num;
inline constexpr uint32_t accent_h160 = (uint32_t)kTokens[320].num;
inline constexpr uint32_t accent_h170 = (uint32_t)kTokens[321].num;
inline constexpr uint32_t accent_h180 = (uint32_t)kTokens[322].num;
inline constexpr uint32_t accent_h190 = (uint32_t)kTokens[323].num;
inline constexpr uint32_t accent_h200 = (uint32_t)kTokens[324].num;
inline constexpr uint32_t accent_h210 = (uint32_t)kTokens[325].num;
inline constexpr uint32_t accent_h220 = (uint32_t)kTokens[326].num;
inline constexpr uint32_t accent_h230 = (uint32_t)kTokens[327].num;
inline constexpr uint32_t accent_h240 = (uint32_t)kTokens[328].num;
inline constexpr uint32_t accent_h250 = (uint32_t)kTokens[329].num;
inline constexpr uint32_t accent_h260 = (uint32_t)kTokens[330].num;
inline constexpr uint32_t accent_h270 = (uint32_t)kTokens[331].num;
inline constexpr uint32_t accent_h280 = (uint32_t)kTokens[332].num;
inline constexpr uint32_t accent_h290 = (uint32_t)kTokens[333].num;
inline constexpr uint32_t accent_h300 = (uint32_t)kTokens[334].num;
inline constexpr uint32_t accent_h310 = (uint32_t)kTokens[335].num;
inline constexpr uint32_t accent_h320 = (uint32_t)kTokens[336].num;
inline constexpr uint32_t accent_h330 = (uint32_t)kTokens[337].num;
inline constexpr uint32_t accent_h340 = (uint32_t)kTokens[338].num;
inline constexpr uint32_t accent_h350 = (uint32_t)kTokens[339].num;
inline constexpr uint32_t color_ink = (uint32_t)kTokens[340].num;
inline constexpr uint32_t light_bg = (uint32_t)kTokens[341].num;
inline constexpr uint32_t light_bgElevated = (uint32_t)kTokens[342].num;
inline constexpr uint32_t light_tile = (uint32_t)kTokens[343].num;
inline constexpr uint32_t light_tilePressed = (uint32_t)kTokens[344].num;
inline constexpr uint32_t light_border = (uint32_t)kTokens[345].num;
inline constexpr uint32_t light_pageHeader = (uint32_t)kTokens[346].num;
inline constexpr uint32_t light_pivotInactive = (uint32_t)kTokens[347].num;
inline constexpr uint32_t light_ink = (uint32_t)kTokens[348].num;
inline constexpr int32_t accent_light_lumMax = (int32_t)kTokens[349].num;
inline constexpr uint32_t accent_light_default = (uint32_t)kTokens[350].num;
inline constexpr uint32_t accent_light_brightDefault = (uint32_t)kTokens[351].num;
inline constexpr uint32_t accent_light_h0 = (uint32_t)kTokens[352].num;
inline constexpr uint32_t accent_light_h10 = (uint32_t)kTokens[353].num;
inline constexpr uint32_t accent_light_h20 = (uint32_t)kTokens[354].num;
inline constexpr uint32_t accent_light_h30 = (uint32_t)kTokens[355].num;
inline constexpr uint32_t accent_light_h40 = (uint32_t)kTokens[356].num;
inline constexpr uint32_t accent_light_h50 = (uint32_t)kTokens[357].num;
inline constexpr uint32_t accent_light_h60 = (uint32_t)kTokens[358].num;
inline constexpr uint32_t accent_light_h70 = (uint32_t)kTokens[359].num;
inline constexpr uint32_t accent_light_h80 = (uint32_t)kTokens[360].num;
inline constexpr uint32_t accent_light_h90 = (uint32_t)kTokens[361].num;
inline constexpr uint32_t accent_light_h100 = (uint32_t)kTokens[362].num;
inline constexpr uint32_t accent_light_h110 = (uint32_t)kTokens[363].num;
inline constexpr uint32_t accent_light_h120 = (uint32_t)kTokens[364].num;
inline constexpr uint32_t accent_light_h130 = (uint32_t)kTokens[365].num;
inline constexpr uint32_t accent_light_h140 = (uint32_t)kTokens[366].num;
inline constexpr uint32_t accent_light_h150 = (uint32_t)kTokens[367].num;
inline constexpr uint32_t accent_light_h160 = (uint32_t)kTokens[368].num;
inline constexpr uint32_t accent_light_h170 = (uint32_t)kTokens[369].num;
inline constexpr uint32_t accent_light_h180 = (uint32_t)kTokens[370].num;
inline constexpr uint32_t accent_light_h190 = (uint32_t)kTokens[371].num;
inline constexpr uint32_t accent_light_h200 = (uint32_t)kTokens[372].num;
inline constexpr uint32_t accent_light_h210 = (uint32_t)kTokens[373].num;
inline constexpr uint32_t accent_light_h220 = (uint32_t)kTokens[374].num;
inline constexpr uint32_t accent_light_h230 = (uint32_t)kTokens[375].num;
inline constexpr uint32_t accent_light_h240 = (uint32_t)kTokens[376].num;
inline constexpr uint32_t accent_light_h250 = (uint32_t)kTokens[377].num;
inline constexpr uint32_t accent_light_h260 = (uint32_t)kTokens[378].num;
inline constexpr uint32_t accent_light_h270 = (uint32_t)kTokens[379].num;
inline constexpr uint32_t accent_light_h280 = (uint32_t)kTokens[380].num;
inline constexpr uint32_t accent_light_h290 = (uint32_t)kTokens[381].num;
inline constexpr uint32_t accent_light_h300 = (uint32_t)kTokens[382].num;
inline constexpr uint32_t accent_light_h310 = (uint32_t)kTokens[383].num;
inline constexpr uint32_t accent_light_h320 = (uint32_t)kTokens[384].num;
inline constexpr uint32_t accent_light_h330 = (uint32_t)kTokens[385].num;
inline constexpr uint32_t accent_light_h340 = (uint32_t)kTokens[386].num;
inline constexpr uint32_t accent_light_h350 = (uint32_t)kTokens[387].num;
inline constexpr int32_t focus_border = (int32_t)kTokens[388].num;
inline constexpr int32_t scrollbar_width = (int32_t)kTokens[389].num;
inline constexpr int32_t scrollbar_x = (int32_t)kTokens[390].num;
inline constexpr int32_t scrollbar_min = (int32_t)kTokens[391].num;
inline constexpr int32_t scrollbar_alpha = (int32_t)kTokens[392].num;
inline constexpr int32_t scrollbar_hold = (int32_t)kTokens[393].num;
inline constexpr int32_t scrollbar_fade = (int32_t)kTokens[394].num;
inline constexpr int32_t edge = (int32_t)kTokens[395].num;
inline constexpr int32_t hubEdge = (int32_t)kTokens[396].num;
inline constexpr int32_t homeTextX = (int32_t)kTokens[397].num;
inline constexpr int32_t homePitch = (int32_t)kTokens[398].num;
inline constexpr int32_t homeFirstBaseline = (int32_t)kTokens[399].num;
inline constexpr int32_t homeSubtitleX = (int32_t)kTokens[400].num;
inline constexpr int32_t homeSubtitleDrop = (int32_t)kTokens[401].num;
inline constexpr int32_t homeSubtitleTailDrop = (int32_t)kTokens[402].num;
inline constexpr int32_t homeWatermarkBaseline = (int32_t)kTokens[403].num;
inline constexpr int32_t qpPeekScale = (int32_t)kTokens[404].num;
inline constexpr int32_t qpPeekX = (int32_t)kTokens[405].num;
inline constexpr int32_t qpPeekY = (int32_t)kTokens[406].num;
inline constexpr int32_t qpPeekAlpha = (int32_t)kTokens[407].num;
inline constexpr int32_t headerBand = (int32_t)kTokens[408].num;
inline constexpr int32_t headerXHeightBottom = (int32_t)kTokens[409].num;
inline constexpr int32_t pivotTop = (int32_t)kTokens[410].num;
inline constexpr int32_t pivotBottom = (int32_t)kTokens[411].num;
inline constexpr int32_t pivotBaseline = (int32_t)kTokens[412].num;
inline constexpr int32_t pivotGap = (int32_t)kTokens[413].num;
inline constexpr int32_t pivotActiveGap = (int32_t)kTokens[414].num;
inline constexpr int32_t pivotLeadGap = (int32_t)kTokens[415].num;
inline constexpr int32_t contentTop = (int32_t)kTokens[416].num;
inline constexpr int32_t page_headerX = (int32_t)kTokens[417].num;
inline constexpr int32_t page_headerBaseline = (int32_t)kTokens[418].num;
inline constexpr int32_t page_pivotBaseline = (int32_t)kTokens[419].num;
inline constexpr int32_t page_contentTop = (int32_t)kTokens[420].num;
inline constexpr int32_t page_listClipDrop = (int32_t)kTokens[421].num;
inline constexpr int32_t page_countBaseline = (int32_t)kTokens[422].num;
inline constexpr int32_t page_albumHeaderX = (int32_t)kTokens[423].num;
inline constexpr int32_t page_settingsHeaderX = (int32_t)kTokens[424].num;
inline constexpr int32_t page_settingsHeaderAlpha = (int32_t)kTokens[425].num;
inline constexpr int32_t page_rowTitle = (int32_t)kTokens[426].num;
inline constexpr int32_t tileS = (int32_t)kTokens[427].num;
inline constexpr int32_t gridTile = (int32_t)kTokens[428].num;
inline constexpr int32_t gridX = (int32_t)kTokens[429].num;
inline constexpr int32_t gridGap = (int32_t)kTokens[430].num;
inline constexpr int32_t gutter = (int32_t)kTokens[431].num;
inline constexpr int32_t gridCols = (int32_t)kTokens[432].num;
inline constexpr int32_t tileCaptionDrop = (int32_t)kTokens[433].num;
inline constexpr int32_t tileCaptionPitch = (int32_t)kTokens[434].num;
inline constexpr int32_t tileCaptionBand = (int32_t)kTokens[435].num;
inline constexpr int32_t tileCellH = (int32_t)kTokens[436].num;
inline constexpr int32_t tileRowPitch = (int32_t)kTokens[437].num;
inline constexpr int32_t tileL = (int32_t)kTokens[438].num;
inline constexpr int32_t tileLGutter = (int32_t)kTokens[439].num;
inline constexpr int32_t letterTileBorder = (int32_t)kTokens[440].num;
inline constexpr int32_t letterTileBorderAlpha = (int32_t)kTokens[441].num;
inline constexpr int32_t letterTileBorderFocused = (int32_t)kTokens[442].num;
inline constexpr int32_t boxLine = (int32_t)kTokens[443].num;
inline constexpr int32_t boxLineAlpha = (int32_t)kTokens[444].num;
inline constexpr int32_t boxInset = (int32_t)kTokens[445].num;
inline constexpr int32_t boxCaptionPitch = (int32_t)kTokens[446].num;
inline constexpr int32_t boxCaptionX = (int32_t)kTokens[447].num;
inline constexpr int32_t boxCaptionBase = (int32_t)kTokens[448].num;
inline constexpr int32_t boxLines = (int32_t)kTokens[449].num;
inline constexpr int32_t boxLinesPlaying = (int32_t)kTokens[450].num;
inline constexpr int32_t letterInsetX = (int32_t)kTokens[451].num;
inline constexpr int32_t letterInsetBaseline = (int32_t)kTokens[452].num;
inline constexpr int32_t rowHeight = (int32_t)kTokens[453].num;
inline constexpr int32_t rowTextInset = (int32_t)kTokens[454].num;
inline constexpr int32_t rowCollection = (int32_t)kTokens[455].num;
inline constexpr int32_t rowPlayRing = (int32_t)kTokens[456].num;
inline constexpr int32_t rowPlayRingX = (int32_t)kTokens[457].num;
inline constexpr int32_t rowCollectionTextX = (int32_t)kTokens[458].num;
inline constexpr int32_t rowThumb = (int32_t)kTokens[459].num;
inline constexpr int32_t rowThumbGap = (int32_t)kTokens[460].num;
inline constexpr int32_t rowThumbDrop = (int32_t)kTokens[461].num;
inline constexpr int32_t rowThumbIndent = (int32_t)kTokens[462].num;
inline constexpr int32_t rowCountDrop = (int32_t)kTokens[463].num;
inline constexpr int32_t dividerTileCollection = (int32_t)kTokens[464].num;
inline constexpr int32_t dividerTile = (int32_t)kTokens[465].num;
inline constexpr int32_t rowRing = (int32_t)kTokens[466].num;
inline constexpr int32_t songIndent = (int32_t)kTokens[467].num;
inline constexpr int32_t songSubDrop = (int32_t)kTokens[468].num;
inline constexpr int32_t rowSong = (int32_t)kTokens[469].num;
inline constexpr int32_t detailRow = (int32_t)kTokens[470].num;
inline constexpr int32_t detailNameDrop = (int32_t)kTokens[471].num;
inline constexpr int32_t detailNameBaseline = (int32_t)kTokens[472].num;
inline constexpr int32_t detailRingTop = (int32_t)kTokens[473].num;
inline constexpr int32_t detailRing = (int32_t)kTokens[474].num;
inline constexpr int32_t detailRingGap = (int32_t)kTokens[475].num;
inline constexpr int32_t detailRingCount = (int32_t)kTokens[476].num;
inline constexpr int32_t detailRingInset = (int32_t)kTokens[477].num;
inline constexpr int32_t detailLabelDrop = (int32_t)kTokens[478].num;
inline constexpr int32_t detailLabelBaseline = (int32_t)kTokens[479].num;
inline constexpr int32_t detailRowsTop = (int32_t)kTokens[480].num;
inline constexpr int32_t detailTextX = (int32_t)kTokens[481].num;
inline constexpr int32_t detailTitleDrop = (int32_t)kTokens[482].num;
inline constexpr int32_t detailTitlePitch = (int32_t)kTokens[483].num;
inline constexpr int32_t detailTitleLines = (int32_t)kTokens[484].num;
inline constexpr int32_t detailSubPitch = (int32_t)kTokens[485].num;
inline constexpr int32_t detailRingX0 = (int32_t)kTokens[486].num;
inline constexpr int32_t detailRingX1 = (int32_t)kTokens[487].num;
inline constexpr int32_t detailRingX2 = (int32_t)kTokens[488].num;
inline constexpr int32_t detailBlockRing = (int32_t)kTokens[489].num;
inline constexpr int32_t albumArtX = (int32_t)kTokens[490].num;
inline constexpr int32_t albumArtTop = (int32_t)kTokens[491].num;
inline constexpr int32_t albcolTop = (int32_t)kTokens[492].num;
inline constexpr int32_t albcolPitch = (int32_t)kTokens[493].num;
inline constexpr int32_t albcolRing = (int32_t)kTokens[494].num;
inline constexpr int32_t albcolRingInset = (int32_t)kTokens[495].num;
inline constexpr int32_t albcolRingDrop = (int32_t)kTokens[496].num;
inline constexpr int32_t albcolTextGap = (int32_t)kTokens[497].num;
inline constexpr int32_t albcolTitleTop = (int32_t)kTokens[498].num;
inline constexpr int32_t albcolTitlePitch = (int32_t)kTokens[499].num;
inline constexpr int32_t albcolTitleLines = (int32_t)kTokens[500].num;
inline constexpr int32_t albcolArtistPitch = (int32_t)kTokens[501].num;
inline constexpr int32_t albcolTrackDrop = (int32_t)kTokens[502].num;
inline constexpr int32_t albcolTrackPitch = (int32_t)kTokens[503].num;
inline constexpr int32_t albcolTrackTail = (int32_t)kTokens[504].num;
inline constexpr int32_t albcolLetter = (int32_t)kTokens[505].num;
inline constexpr int32_t albumRowsGap = (int32_t)kTokens[506].num;
inline constexpr int32_t albumRowsTop = (int32_t)kTokens[507].num;
inline constexpr int32_t albumRingCx0 = (int32_t)kTokens[508].num;
inline constexpr int32_t albumRingCx1 = (int32_t)kTokens[509].num;
inline constexpr int32_t albumRingCx2 = (int32_t)kTokens[510].num;
inline constexpr int32_t albumRingFade = (int32_t)kTokens[511].num;
inline constexpr int32_t settingsPitch = (int32_t)kTokens[512].num;
inline constexpr int32_t settingsLabelBaselineInset = (int32_t)kTokens[513].num;
inline constexpr int32_t settingsSwatch = (int32_t)kTokens[514].num;
inline constexpr int32_t settingsSwatchGap = (int32_t)kTokens[515].num;
inline constexpr int32_t settingsTitlePitch = (int32_t)kTokens[516].num;
inline constexpr int32_t settingsSubPad = (int32_t)kTokens[517].num;
inline constexpr int32_t settingsValueFocused = (int32_t)kTokens[518].num;
inline constexpr int32_t settingsValueDim = (int32_t)kTokens[519].num;
inline constexpr int32_t eqValueGap = (int32_t)kTokens[520].num;
inline constexpr int32_t queueCountBaseline = (int32_t)kTokens[521].num;
inline constexpr int32_t queueRowsTop = (int32_t)kTokens[522].num;
inline constexpr int32_t backRing = (int32_t)kTokens[523].num;
inline constexpr int32_t backRingStroke = (int32_t)kTokens[524].num;
inline constexpr int32_t backRingX = (int32_t)kTokens[525].num;
inline constexpr int32_t backRingY = (int32_t)kTokens[526].num;
inline constexpr int32_t npBackRing = (int32_t)kTokens[527].num;
inline constexpr int32_t npBackRingStroke = (int32_t)kTokens[528].num;
inline constexpr int32_t npBackRingX = (int32_t)kTokens[529].num;
inline constexpr int32_t npBackRingY = (int32_t)kTokens[530].num;
inline constexpr int32_t npBackGlyph = (int32_t)kTokens[531].num;
inline constexpr int32_t touchSlop = (int32_t)kTokens[532].num;
inline constexpr int32_t flingCap = (int32_t)kTokens[533].num;
inline constexpr int32_t flingStop = (int32_t)kTokens[534].num;
inline constexpr int32_t flingMin = (int32_t)kTokens[535].num;
inline constexpr int32_t npTextTop = (int32_t)kTokens[536].num;
inline constexpr int32_t npAlbumBaseline = (int32_t)kTokens[537].num;
inline constexpr int32_t npArtistY = (int32_t)kTokens[538].num;
inline constexpr int32_t npAlbumY = (int32_t)kTokens[539].num;
inline constexpr int32_t npFromBaseline = (int32_t)kTokens[540].num;
inline constexpr int32_t npArtTop = (int32_t)kTokens[541].num;
inline constexpr int32_t npArt = (int32_t)kTokens[542].num;
inline constexpr int32_t npProgressY = (int32_t)kTokens[543].num;
inline constexpr int32_t npProgressThick = (int32_t)kTokens[544].num;
inline constexpr int32_t npTimeDrop = (int32_t)kTokens[545].num;
inline constexpr int32_t npBarHeight = (int32_t)kTokens[546].num;
inline constexpr int32_t npBarGap = (int32_t)kTokens[547].num;
inline constexpr int32_t npBarTrack = (int32_t)kTokens[548].num;
inline constexpr int32_t npTimeBaseline = (int32_t)kTokens[549].num;
inline constexpr int32_t npTitleY = (int32_t)kTokens[550].num;
inline constexpr int32_t npTextX = (int32_t)kTokens[551].num;
inline constexpr int32_t npArtX = (int32_t)kTokens[552].num;
inline constexpr int32_t npTextRight = (int32_t)kTokens[553].num;
inline constexpr int32_t npNextIndent = (int32_t)kTokens[554].num;
inline constexpr int32_t npNextPitch = (int32_t)kTokens[555].num;
inline constexpr int32_t npNextDrop = (int32_t)kTokens[556].num;
inline constexpr int32_t npNextLinePitch = (int32_t)kTokens[557].num;
inline constexpr int32_t npNextCount = (int32_t)kTokens[558].num;
inline constexpr int32_t npNextNavCount = (int32_t)kTokens[559].num;
inline constexpr int32_t npRing = (int32_t)kTokens[560].num;
inline constexpr int32_t npRingStroke = (int32_t)kTokens[561].num;
inline constexpr int32_t npRepeatOne = (int32_t)kTokens[562].num;
inline constexpr int32_t npRepeatOneR = (int32_t)kTokens[563].num;
inline constexpr int32_t npRepeatOneAt = (int32_t)kTokens[564].num;
inline constexpr int32_t npRepeatOneSweep = (int32_t)kTokens[565].num;
inline constexpr int32_t npRingY = (int32_t)kTokens[566].num;
inline constexpr int32_t npRingNavY = (int32_t)kTokens[567].num;
inline constexpr int32_t npRingX0 = (int32_t)kTokens[568].num;
inline constexpr int32_t npRingX1 = (int32_t)kTokens[569].num;
inline constexpr int32_t npRingX2 = (int32_t)kTokens[570].num;
inline constexpr int32_t npRingCx0 = (int32_t)kTokens[571].num;
inline constexpr int32_t npRingCx1 = (int32_t)kTokens[572].num;
inline constexpr int32_t npRingCx2 = (int32_t)kTokens[573].num;
inline constexpr int32_t npBtGlyph = (int32_t)kTokens[574].num;
inline constexpr int32_t seekStepMs = (int32_t)kTokens[575].num;
inline constexpr int32_t seekHoldMs = (int32_t)kTokens[576].num;
inline constexpr int32_t seekTickMs = (int32_t)kTokens[577].num;
inline constexpr int32_t seekTickStepMs = (int32_t)kTokens[578].num;
inline constexpr int32_t seekEndMarginMs = (int32_t)kTokens[579].num;
inline constexpr int32_t seekRampMs = (int32_t)kTokens[580].num;
inline constexpr int32_t seekStageMs = (int32_t)kTokens[581].num;
inline constexpr int32_t seekStepMaxMs = (int32_t)kTokens[582].num;
inline constexpr int32_t seekRunInMs = (int32_t)kTokens[583].num;
inline constexpr int32_t seekReadoutHold = (int32_t)kTokens[584].num;
inline constexpr int32_t seekNumberJoin = (int32_t)kTokens[585].num;
inline constexpr int32_t statusHeight = (int32_t)kTokens[586].num;
inline constexpr int32_t statusTop = (int32_t)kTokens[587].num;
inline constexpr int32_t statusGap = (int32_t)kTokens[588].num;
inline constexpr int32_t npStatusHeight = (int32_t)kTokens[589].num;
inline constexpr int32_t npStatusTop = (int32_t)kTokens[590].num;
inline constexpr int32_t npStatusRight = (int32_t)kTokens[591].num;
inline constexpr int32_t npStatusGap = (int32_t)kTokens[592].num;
inline constexpr int32_t npStatusText = (int32_t)kTokens[593].num;
inline constexpr int32_t npStatusBatteryW = (int32_t)kTokens[594].num;
inline constexpr int32_t npStatusBatteryH = (int32_t)kTokens[595].num;
inline constexpr int32_t npStatusBatteryNub = (int32_t)kTokens[596].num;
inline constexpr int32_t npStatusBatteryNubH = (int32_t)kTokens[597].num;
inline constexpr int32_t statusBatteryX = (int32_t)kTokens[598].num;
inline constexpr int32_t statusBatteryY = (int32_t)kTokens[599].num;
inline constexpr int32_t statusBatteryW = (int32_t)kTokens[600].num;
inline constexpr int32_t statusBatteryH = (int32_t)kTokens[601].num;
inline constexpr int32_t saverArt = (int32_t)kTokens[602].num;
inline constexpr int32_t saverBottomMargin = (int32_t)kTokens[603].num;
inline constexpr int32_t saverFourthBaseline = (int32_t)kTokens[604].num;
inline constexpr int32_t saverAlbumPitch = (int32_t)kTokens[605].num;
inline constexpr int32_t saverClockBaseline = (int32_t)kTokens[606].num;
inline constexpr int32_t lockArt = (int32_t)kTokens[607].num;
inline constexpr int32_t lockBtGlyph = (int32_t)kTokens[608].num;
inline constexpr int32_t lockArtY = (int32_t)kTokens[609].num;
inline constexpr int32_t lockTextX = (int32_t)kTokens[610].num;
inline constexpr int32_t lockTitleDrop = (int32_t)kTokens[611].num;
inline constexpr int32_t lockArtistPitch = (int32_t)kTokens[612].num;
inline constexpr int32_t lockAlbumPitch = (int32_t)kTokens[613].num;
inline constexpr int32_t overlayRing = (int32_t)kTokens[614].num;
inline constexpr int32_t overlayGlyph = (int32_t)kTokens[615].num;
inline constexpr int32_t overlayGlyphOffset = (int32_t)kTokens[616].num;
inline constexpr int32_t toastHeight = (int32_t)kTokens[617].num;
inline constexpr int32_t toastArtistBaseline = (int32_t)kTokens[618].num;
inline constexpr int32_t toastTitleBaseline = (int32_t)kTokens[619].num;
inline constexpr int32_t toastLineHeight = (int32_t)kTokens[620].num;
inline constexpr int32_t toastLineBaseline = (int32_t)kTokens[621].num;
inline constexpr int32_t toastLineX = (int32_t)kTokens[622].num;
inline constexpr int32_t toastLineEnd = (int32_t)kTokens[623].num;
inline constexpr int32_t jumpCols = (int32_t)kTokens[624].num;
inline constexpr int32_t jumpGap = (int32_t)kTokens[625].num;
inline constexpr int32_t jumpLeft = (int32_t)kTokens[626].num;
inline constexpr int32_t jumpPitch = (int32_t)kTokens[627].num;
inline constexpr int32_t jumpCells = (int32_t)kTokens[628].num;
inline constexpr int32_t jumpTop = (int32_t)kTokens[629].num;
inline constexpr int32_t jumpExitCx = (int32_t)kTokens[630].num;
inline constexpr int32_t jumpExitTop = (int32_t)kTokens[631].num;
inline constexpr int32_t jumpLetterInsetX = (int32_t)kTokens[632].num;
inline constexpr int32_t jumpLetterInsetBaseline = (int32_t)kTokens[633].num;
inline constexpr int32_t jumpSearchGlyph = (int32_t)kTokens[634].num;
inline constexpr int32_t jumpSearchH = (int32_t)kTokens[635].num;
inline constexpr int32_t searchBoxH = (int32_t)kTokens[636].num;
inline constexpr int32_t searchBoxGap = (int32_t)kTokens[637].num;
inline constexpr int32_t searchBoxInset = (int32_t)kTokens[638].num;
inline constexpr int32_t searchBoxDescentGap = (int32_t)kTokens[639].num;
inline constexpr int32_t searchBoxBorder = (int32_t)kTokens[640].num;
inline constexpr int32_t searchBoxBorderAlpha = (int32_t)kTokens[641].num;
inline constexpr int32_t searchBoxFillAlpha = (int32_t)kTokens[642].num;
inline constexpr int32_t kb_fieldTop = (int32_t)kTokens[643].num;
inline constexpr int32_t kb_fieldH = (int32_t)kTokens[644].num;
inline constexpr int32_t kb_fieldText = (int32_t)kTokens[645].num;
inline constexpr int32_t kb_cursorW = (int32_t)kTokens[646].num;
inline constexpr int32_t kb_keyW = (int32_t)kTokens[647].num;
inline constexpr int32_t kb_keyH = (int32_t)kTokens[648].num;
inline constexpr int32_t kb_top = (int32_t)kTokens[649].num;
inline constexpr int32_t kb_toggleLandW = (int32_t)kTokens[650].num;
inline constexpr int32_t kb_coverHalf = (int32_t)kTokens[651].num;
inline constexpr int32_t kb_qPanelH = (int32_t)kTokens[652].num;
inline constexpr int32_t glyphBox = (int32_t)kTokens[653].num;
inline constexpr int32_t glyphStroke = (int32_t)kTokens[654].num;
inline constexpr int32_t ringStrokeFocused = (int32_t)kTokens[655].num;
inline constexpr int32_t ringStrokeIdle = (int32_t)kTokens[656].num;
inline constexpr int32_t ringArcStart = (int32_t)kTokens[657].num;
inline constexpr int32_t overlayPlusY = (int32_t)kTokens[658].num;
inline constexpr int32_t overlayAnchorH = (int32_t)kTokens[659].num;
inline constexpr int32_t overlayAnchorScale = (int32_t)kTokens[660].num;
inline constexpr int32_t overlayRingY = (int32_t)kTokens[661].num;
inline constexpr int32_t overlayMinusY = (int32_t)kTokens[662].num;
inline constexpr int32_t overlayLabelDrop = (int32_t)kTokens[663].num;
inline constexpr int32_t overlayBottomMargin = (int32_t)kTokens[664].num;
inline constexpr int32_t overlayTextPitch = (int32_t)kTokens[665].num;
inline constexpr int32_t overlayTitleBottom = (int32_t)kTokens[666].num;
inline constexpr int32_t overlayLit = (int32_t)kTokens[667].num;
inline constexpr int32_t overlayDim = (int32_t)kTokens[668].num;
inline constexpr int32_t vol_ring = (int32_t)kTokens[669].num;
inline constexpr int32_t vol_ringStroke = (int32_t)kTokens[670].num;
inline constexpr int32_t vol_hit = (int32_t)kTokens[671].num;
inline constexpr int32_t vol_plus = (int32_t)kTokens[672].num;
inline constexpr int32_t vol_minus = (int32_t)kTokens[673].num;
inline constexpr int32_t vol_pause = (int32_t)kTokens[674].num;
inline constexpr int32_t vol_playScale = (int32_t)kTokens[675].num;
inline constexpr int32_t vol_skip = (int32_t)kTokens[676].num;
inline constexpr int32_t vol_skipX = (int32_t)kTokens[677].num;
inline constexpr int32_t vol_pauseGap = (int32_t)kTokens[678].num;
inline constexpr int32_t vol_glowSkip = (int32_t)kTokens[679].num;
inline constexpr int32_t vol_glowRing = (int32_t)kTokens[680].num;
inline constexpr int32_t pressGlowDilate = (int32_t)kTokens[681].num;
inline constexpr int32_t pressGlow = (int32_t)kTokens[682].num;
inline constexpr int32_t pressGlowAlpha = (int32_t)kTokens[683].num;
inline constexpr int32_t homeGlowDilate = (int32_t)kTokens[684].num;
inline constexpr int32_t homeGlow = (int32_t)kTokens[685].num;
inline constexpr int32_t homeGlowAlpha = (int32_t)kTokens[686].num;
inline constexpr int32_t tileGlowDilate = (int32_t)kTokens[687].num;
inline constexpr int32_t tileGlow = (int32_t)kTokens[688].num;
inline constexpr int32_t tileGlowAlpha = (int32_t)kTokens[689].num;
inline constexpr int32_t vol_discAlpha = (int32_t)kTokens[690].num;
inline constexpr int32_t vol_number = (int32_t)kTokens[691].num;
inline constexpr int32_t vol_label = (int32_t)kTokens[692].num;
inline constexpr int32_t vol_labelY = (int32_t)kTokens[693].num;
inline constexpr int32_t vol_exit = (int32_t)kTokens[694].num;
inline constexpr int32_t vol_plusY = (int32_t)kTokens[695].num;
inline constexpr int32_t vol_numberY = (int32_t)kTokens[696].num;
inline constexpr int32_t vol_numberX = (int32_t)kTokens[697].num;
inline constexpr int32_t vol_numberClear = (int32_t)kTokens[698].num;
inline constexpr int32_t vol_ringY = (int32_t)kTokens[699].num;
inline constexpr int32_t vol_minusY = (int32_t)kTokens[700].num;
inline constexpr int32_t vol_slideStride = (int32_t)kTokens[701].num;
inline constexpr int32_t vol_tilt = (int32_t)kTokens[702].num;
inline constexpr int32_t vol_tiltReach = (int32_t)kTokens[703].num;
inline constexpr int32_t vol_exitX = (int32_t)kTokens[704].num;
inline constexpr int32_t vol_exitY = (int32_t)kTokens[705].num;
inline constexpr int32_t vol_textX = (int32_t)kTokens[706].num;
inline constexpr int32_t vol_textY = (int32_t)kTokens[707].num;
inline constexpr int32_t vol_textGap = (int32_t)kTokens[708].num;
inline constexpr int32_t vol_textPitch = (int32_t)kTokens[709].num;
inline constexpr int32_t vol_textClip = (int32_t)kTokens[710].num;
inline constexpr int32_t vol_textClear = (int32_t)kTokens[711].num;
inline constexpr int32_t vol_seekX = (int32_t)kTokens[712].num;
inline constexpr int32_t vol_seekRight = (int32_t)kTokens[713].num;
inline constexpr int32_t vol_seekDrop = (int32_t)kTokens[714].num;
inline constexpr int32_t batteryLowPercent = (int32_t)kTokens[715].num;
inline constexpr int32_t qpEdge = (int32_t)kTokens[716].num;
inline constexpr int32_t qpTile = (int32_t)kTokens[717].num;
inline constexpr int32_t qpGutter = (int32_t)kTokens[718].num;
inline constexpr int32_t qpW = (int32_t)kTokens[719].num;
inline constexpr int32_t qpFirstBaseline = (int32_t)kTokens[720].num;
inline constexpr int32_t qpContentDrop = (int32_t)kTokens[721].num;
inline constexpr int32_t qpSectionGap = (int32_t)kTokens[722].num;
inline constexpr int32_t qpHintDrop = (int32_t)kTokens[723].num;
inline constexpr int32_t qpHintPitch = (int32_t)kTokens[724].num;
inline constexpr int32_t qpHintW = (int32_t)kTokens[725].num;
inline constexpr int32_t qpTilePad = (int32_t)kTokens[726].num;
inline constexpr int32_t qpTextX = (int32_t)kTokens[727].num;
inline constexpr int32_t qpBaseline = (int32_t)kTokens[728].num;
inline constexpr int32_t qpTileTop = (int32_t)kTokens[729].num;
inline constexpr int32_t qpHintBase = (int32_t)kTokens[730].num;
inline constexpr int32_t qpHintStep = (int32_t)kTokens[731].num;
inline constexpr int32_t qpHintGap = (int32_t)kTokens[732].num;
inline constexpr int32_t qpEndPad = (int32_t)kTokens[733].num;
inline constexpr int32_t qpPlayTop = (int32_t)kTokens[734].num;
inline constexpr int32_t qpPlayGap = (int32_t)kTokens[735].num;
inline constexpr int32_t homeBarX = (int32_t)kTokens[736].num;
inline constexpr int32_t homeBarTop = (int32_t)kTokens[737].num;
inline constexpr int32_t homeBarH = (int32_t)kTokens[738].num;
inline constexpr int32_t focusBandBottom = (int32_t)kTokens[739].num;
inline constexpr int32_t motion_perspective = (int32_t)kTokens[740].num;
inline constexpr int32_t motion_homeEnter = (int32_t)kTokens[741].num;
inline constexpr int32_t motion_homeEnterPeek = (int32_t)kTokens[742].num;
inline constexpr int32_t motion_homeEnterStagger = (int32_t)kTokens[743].num;
inline constexpr int32_t motion_homeEnterShift = (int32_t)kTokens[744].num;
inline constexpr int32_t motion_swap = (int32_t)kTokens[745].num;
inline constexpr int32_t motion_leave = (int32_t)kTokens[746].num;
inline constexpr int32_t motion_headerZoom = (int32_t)kTokens[747].num;
inline constexpr int32_t motion_headerZoomX = (int32_t)kTokens[748].num;
inline constexpr int32_t motion_headerZoomY = (int32_t)kTokens[749].num;
inline constexpr int32_t motion_headerDelay = (int32_t)kTokens[750].num;
inline constexpr int32_t motion_header = (int32_t)kTokens[751].num;
inline constexpr int32_t motion_pivotInX = (int32_t)kTokens[752].num;
inline constexpr int32_t motion_pivotInY = (int32_t)kTokens[753].num;
inline constexpr int32_t motion_pivotDelay = (int32_t)kTokens[754].num;
inline constexpr int32_t motion_pivotIn = (int32_t)kTokens[755].num;
inline constexpr int32_t motion_pivotFade = (int32_t)kTokens[756].num;
inline constexpr int32_t motion_groundDelay = (int32_t)kTokens[757].num;
inline constexpr int32_t motion_ground = (int32_t)kTokens[758].num;
inline constexpr int32_t motion_contentScale = (int32_t)kTokens[759].num;
inline constexpr int32_t motion_contentX = (int32_t)kTokens[760].num;
inline constexpr int32_t motion_contentY = (int32_t)kTokens[761].num;
inline constexpr int32_t motion_contentDelay = (int32_t)kTokens[762].num;
inline constexpr int32_t motion_content = (int32_t)kTokens[763].num;
inline constexpr int32_t motion_t2Swap = (int32_t)kTokens[764].num;
inline constexpr int32_t motion_t2Word = (int32_t)kTokens[765].num;
inline constexpr int32_t motion_t2BaseDelay = (int32_t)kTokens[766].num;
inline constexpr int32_t motion_t2Base = (int32_t)kTokens[767].num;
inline constexpr int32_t motion_t2Peek = (int32_t)kTokens[768].num;
inline constexpr int32_t motion_t2PivotX = (int32_t)kTokens[769].num;
inline constexpr int32_t motion_t2PivotY = (int32_t)kTokens[770].num;
inline constexpr int32_t motion_t2GroundDelay = (int32_t)kTokens[771].num;
inline constexpr int32_t motion_t2Ground = (int32_t)kTokens[772].num;
inline constexpr int32_t motion_t2ContentDelay = (int32_t)kTokens[773].num;
inline constexpr int32_t motion_t2Content = (int32_t)kTokens[774].num;
inline constexpr int32_t motion_t2FadeDelay = (int32_t)kTokens[775].num;
inline constexpr int32_t motion_t2Fade = (int32_t)kTokens[776].num;
inline constexpr int32_t motion_t4hSwap = (int32_t)kTokens[777].num;
inline constexpr int32_t motion_t4hPivot = (int32_t)kTokens[778].num;
inline constexpr int32_t motion_t4hContent = (int32_t)kTokens[779].num;
inline constexpr int32_t motion_t4hItems = (int32_t)kTokens[780].num;
inline constexpr int32_t motion_t4hSubDelay = (int32_t)kTokens[781].num;
inline constexpr int32_t motion_t4hSub = (int32_t)kTokens[782].num;
inline constexpr int32_t motion_t4hPeekDelay = (int32_t)kTokens[783].num;
inline constexpr int32_t motion_t4hPeek = (int32_t)kTokens[784].num;
inline constexpr int32_t motion_t4mDelay = (int32_t)kTokens[785].num;
inline constexpr int32_t motion_t4m = (int32_t)kTokens[786].num;
inline constexpr int32_t motion_t4mFade = (int32_t)kTokens[787].num;
inline constexpr int32_t motion_morphPop = (int32_t)kTokens[788].num;
inline constexpr int32_t motion_morphPush = (int32_t)kTokens[789].num;
inline constexpr int32_t motion_t3mTileDelay = (int32_t)kTokens[790].num;
inline constexpr int32_t motion_t3mTile = (int32_t)kTokens[791].num;
inline constexpr int32_t motion_t3mLabelDelay = (int32_t)kTokens[792].num;
inline constexpr int32_t motion_t3mLabel = (int32_t)kTokens[793].num;
inline constexpr int32_t motion_t3mBaseDelay = (int32_t)kTokens[794].num;
inline constexpr int32_t motion_t3mBase = (int32_t)kTokens[795].num;
inline constexpr int32_t motion_t3mFadeDelay = (int32_t)kTokens[796].num;
inline constexpr int32_t motion_t3mFade = (int32_t)kTokens[797].num;
inline constexpr int32_t motion_wordHoldMax = (int32_t)kTokens[798].num;
inline constexpr int32_t motion_t4hBox = (int32_t)kTokens[799].num;
inline constexpr int32_t motion_contentAfter = (int32_t)kTokens[800].num;
inline constexpr int32_t motion_rowsDy = (int32_t)kTokens[801].num;
inline constexpr int32_t motion_rowsYa = (int32_t)kTokens[802].num;
inline constexpr int32_t motion_t4hRowsYa = (int32_t)kTokens[803].num;
inline constexpr int32_t motion_rowsDx = (int32_t)kTokens[804].num;
inline constexpr int32_t motion_rows = (int32_t)kTokens[805].num;
inline constexpr int32_t motion_rowsT2 = (int32_t)kTokens[806].num;
inline constexpr int32_t motion_rowsT3Fade = (int32_t)kTokens[807].num;
inline constexpr int32_t motion_rowsT3FadeDelay = (int32_t)kTokens[808].num;
inline constexpr int32_t motion_rowsT2Alpha = (int32_t)kTokens[809].num;
inline constexpr int32_t motion_rowsT2Fade = (int32_t)kTokens[810].num;
inline constexpr const char* motion_contentHubRows = kTokens[811].value;
inline constexpr const char* motion_contentPageRows = kTokens[812].value;
inline constexpr const char* motion_leaveFade = kTokens[813].value;
inline constexpr const char* motion_contentZoom = kTokens[814].value;
inline constexpr const char* motion_chromeSlide = kTokens[815].value;
inline constexpr const char* motion_headerForm = kTokens[816].value;
inline constexpr const char* motion_t3mForm = kTokens[817].value;
inline constexpr int32_t motion_tileBack = (int32_t)kTokens[818].num;
inline constexpr int32_t motion_t4aFade = (int32_t)kTokens[819].num;
inline constexpr int32_t motion_t3cFade = (int32_t)kTokens[820].num;
inline constexpr int32_t motion_t3cBackDelay = (int32_t)kTokens[821].num;
inline constexpr int32_t motion_t3cBack = (int32_t)kTokens[822].num;
inline constexpr const char* motion_wordForm = kTokens[823].value;
inline constexpr const char* motion_wordSample = kTokens[824].value;
inline constexpr int32_t motion_slices = (int32_t)kTokens[825].num;
inline constexpr int32_t motion_slicesAlbums = (int32_t)kTokens[826].num;
inline constexpr int32_t motion_slicesSettings = (int32_t)kTokens[827].num;
inline constexpr int32_t motion_pivotOut = (int32_t)kTokens[828].num;
inline constexpr int32_t motion_pivotStrip = (int32_t)kTokens[829].num;
inline constexpr int32_t motion_pivotLabel = (int32_t)kTokens[830].num;
inline constexpr int32_t motion_pivotRows = (int32_t)kTokens[831].num;
inline constexpr int32_t motion_pivotPaneSpeed = (int32_t)kTokens[832].num;
inline constexpr int32_t motion_pivotHeaderParallax = (int32_t)kTokens[833].num;
inline constexpr int32_t motion_pivotRowInShift = (int32_t)kTokens[834].num;
inline constexpr int32_t motion_pivotRowFade = (int32_t)kTokens[835].num;
inline constexpr int32_t motion_quickplay = (int32_t)kTokens[836].num;
inline constexpr int32_t motion_quickplayAngle = (int32_t)kTokens[837].num;
inline constexpr int32_t motion_quickplayScale = (int32_t)kTokens[838].num;
inline constexpr int32_t motion_quickplayAlpha = (int32_t)kTokens[839].num;
inline constexpr int32_t motion_quickplayMenuInset = (int32_t)kTokens[840].num;
inline constexpr int32_t motion_quickplayMenuX = (int32_t)kTokens[841].num;
inline constexpr int32_t motion_quickplayMenuY = (int32_t)kTokens[842].num;
inline constexpr int32_t motion_nowPlayingIn = (int32_t)kTokens[843].num;
inline constexpr int32_t motion_nowPlayingScale = (int32_t)kTokens[844].num;
inline constexpr int32_t motion_nowPlayingOriginX = (int32_t)kTokens[845].num;
inline constexpr int32_t motion_nowPlayingOriginY = (int32_t)kTokens[846].num;
inline constexpr int32_t motion_nowPlayingFade = (int32_t)kTokens[847].num;
inline constexpr int32_t motion_npDark = (int32_t)kTokens[848].num;
inline constexpr int32_t motion_t8OutDelay = (int32_t)kTokens[849].num;
inline constexpr int32_t motion_t8Out = (int32_t)kTokens[850].num;
inline constexpr int32_t motion_t8OutAngle = (int32_t)kTokens[851].num;
inline constexpr int32_t motion_t8OutEnd = (int32_t)kTokens[852].num;
inline constexpr int32_t motion_t8OutHinge = (int32_t)kTokens[853].num;
inline constexpr int32_t motion_t8OutEye = (int32_t)kTokens[854].num;
inline constexpr int32_t motion_t8InFade = (int32_t)kTokens[855].num;
inline constexpr int32_t motion_t8InEye = (int32_t)kTokens[856].num;
inline constexpr int32_t motion_t8InD = (int32_t)kTokens[857].num;
inline constexpr int32_t motion_t8QpHinge = (int32_t)kTokens[858].num;
inline constexpr int32_t motion_t8QpD = (int32_t)kTokens[859].num;
inline constexpr int32_t motion_t8QpEye = (int32_t)kTokens[860].num;
inline constexpr int32_t motion_t8QpCam = (int32_t)kTokens[861].num;
inline constexpr int32_t motion_t8PeekHinge = (int32_t)kTokens[862].num;
inline constexpr int32_t motion_t8PeekD = (int32_t)kTokens[863].num;
inline constexpr int32_t motion_t8PeekEye = (int32_t)kTokens[864].num;
inline constexpr int32_t motion_t7Fade = (int32_t)kTokens[865].num;
inline constexpr int32_t motion_t7Rest = (int32_t)kTokens[866].num;
inline constexpr int32_t motion_t7PlaneAngle = (int32_t)kTokens[867].num;
inline constexpr int32_t motion_t7PlaneHold = (int32_t)kTokens[868].num;
inline constexpr int32_t motion_t7PlaneLand = (int32_t)kTokens[869].num;
inline constexpr int32_t motion_t7SlideX = (int32_t)kTokens[870].num;
inline constexpr int32_t motion_t7SlideHold = (int32_t)kTokens[871].num;
inline constexpr int32_t motion_t7SlideLand = (int32_t)kTokens[872].num;
inline constexpr int32_t motion_t7HingeFrom = (int32_t)kTokens[873].num;
inline constexpr int32_t motion_t7HingeHold = (int32_t)kTokens[874].num;
inline constexpr int32_t motion_t7HingeLand = (int32_t)kTokens[875].num;
inline constexpr int32_t motion_t7HingeTo = (int32_t)kTokens[876].num;
inline constexpr int32_t motion_t7EyeY = (int32_t)kTokens[877].num;
inline constexpr int32_t motion_t7EyeX = (int32_t)kTokens[878].num;
inline constexpr int32_t motion_t7Persp = (int32_t)kTokens[879].num;
inline constexpr int32_t motion_t7PaneD = (int32_t)kTokens[880].num;
inline constexpr int32_t motion_depthSub = (int32_t)kTokens[881].num;
inline constexpr int32_t motion_depthTile = (int32_t)kTokens[882].num;
inline constexpr int32_t motion_npRowZ = (int32_t)kTokens[883].num;
inline constexpr int32_t motion_t7PartArtist = (int32_t)kTokens[884].num;
inline constexpr int32_t motion_t7PartAlbum = (int32_t)kTokens[885].num;
inline constexpr int32_t motion_t7PartTitle = (int32_t)kTokens[886].num;
inline constexpr int32_t motion_t7PartRings = (int32_t)kTokens[887].num;
inline constexpr int32_t motion_t7PartTimeR = (int32_t)kTokens[888].num;
inline constexpr int32_t motion_t7PartTimeL = (int32_t)kTokens[889].num;
inline constexpr int32_t motion_t7PartShuffle = (int32_t)kTokens[890].num;
inline constexpr int32_t motion_t7PartNext = (int32_t)kTokens[891].num;
inline constexpr int32_t motion_t7LandArtist = (int32_t)kTokens[892].num;
inline constexpr int32_t motion_t7LandAlbum = (int32_t)kTokens[893].num;
inline constexpr int32_t motion_t7LandTitle = (int32_t)kTokens[894].num;
inline constexpr int32_t motion_t7LandRings = (int32_t)kTokens[895].num;
inline constexpr int32_t motion_t7LandTimeR = (int32_t)kTokens[896].num;
inline constexpr int32_t motion_t7LandTimeL = (int32_t)kTokens[897].num;
inline constexpr int32_t motion_t7LandShuffle = (int32_t)kTokens[898].num;
inline constexpr int32_t motion_t7LandNext = (int32_t)kTokens[899].num;
inline constexpr int32_t motion_t7Status = (int32_t)kTokens[900].num;
inline constexpr int32_t motion_t7Hinge = (int32_t)kTokens[901].num;
inline constexpr int32_t motion_t7Eye = (int32_t)kTokens[902].num;
inline constexpr int32_t motion_t7PaneEnd = (int32_t)kTokens[903].num;
inline constexpr int32_t motion_t7PaneInk = (int32_t)kTokens[904].num;
inline constexpr int32_t motion_t7HomeEye = (int32_t)kTokens[905].num;
inline constexpr int32_t motion_t7RowDelay = (int32_t)kTokens[906].num;
inline constexpr int32_t motion_t7HomeRowStart = (int32_t)kTokens[907].num;
inline constexpr int32_t motion_t7HomeArtist = (int32_t)kTokens[908].num;
inline constexpr int32_t motion_t7HomeTimeL = (int32_t)kTokens[909].num;
inline constexpr int32_t motion_t7HomeStatus = (int32_t)kTokens[910].num;
inline constexpr int32_t motion_t7FrontRingStart = (int32_t)kTokens[911].num;
inline constexpr int32_t motion_t7FrontPaneEnd = (int32_t)kTokens[912].num;
inline constexpr int32_t motion_t7AlbSlideIn = (int32_t)kTokens[913].num;
inline constexpr int32_t motion_t7AlbSlideInX = (int32_t)kTokens[914].num;
inline constexpr int32_t motion_t7AlbSlide = (int32_t)kTokens[915].num;
inline constexpr int32_t motion_t7AlbSlideX = (int32_t)kTokens[916].num;
inline constexpr int32_t motion_t7AlbFade = (int32_t)kTokens[917].num;
inline constexpr int32_t motion_t7AlbFadeA = (int32_t)kTokens[918].num;
inline constexpr int32_t motion_t7AlbRowsGone = (int32_t)kTokens[919].num;
inline constexpr int32_t motion_t7AlbRow1Gone = (int32_t)kTokens[920].num;
inline constexpr int32_t motion_t7AlbEnd = (int32_t)kTokens[921].num;
inline constexpr int32_t motion_t7DetailStep = (int32_t)kTokens[922].num;
inline constexpr int32_t motion_t7DetailDim = (int32_t)kTokens[923].num;
inline constexpr int32_t motion_t7Detail17Pivot = (int32_t)kTokens[924].num;
inline constexpr int32_t motion_t7Detail17Name = (int32_t)kTokens[925].num;
inline constexpr int32_t motion_t7Detail17Ring0 = (int32_t)kTokens[926].num;
inline constexpr int32_t motion_t7Detail17Ring1 = (int32_t)kTokens[927].num;
inline constexpr int32_t motion_t7Detail17Ring2 = (int32_t)kTokens[928].num;
inline constexpr int32_t motion_t7Detail17Label = (int32_t)kTokens[929].num;
inline constexpr int32_t motion_t7DetailHeadV = (int32_t)kTokens[930].num;
inline constexpr int32_t motion_t7DetailEnd = (int32_t)kTokens[931].num;
inline constexpr const char* motion_npIn = kTokens[932].value;
inline constexpr int32_t motion_npPace = (int32_t)kTokens[933].num;
inline constexpr int32_t motion_npSlices = (int32_t)kTokens[934].num;
inline constexpr int32_t motion_npContentDelay = (int32_t)kTokens[935].num;
inline constexpr int32_t motion_npSlideLand = (int32_t)kTokens[936].num;
inline constexpr int32_t motion_npSlideTextDelay = (int32_t)kTokens[937].num;
inline constexpr int32_t motion_variantFade = (int32_t)kTokens[938].num;
inline constexpr int32_t motion_sheet = (int32_t)kTokens[939].num;
inline constexpr int32_t motion_sheetFade = (int32_t)kTokens[940].num;
inline constexpr int32_t motion_sheetScrimIn = (int32_t)kTokens[941].num;
inline constexpr int32_t motion_sheetScrim = (int32_t)kTokens[942].num;
inline constexpr int32_t motion_sheetClose = (int32_t)kTokens[943].num;
inline constexpr int32_t motion_sheetCloseFade = (int32_t)kTokens[944].num;
inline constexpr int32_t motion_sheetScrimOut = (int32_t)kTokens[945].num;
inline constexpr int32_t motion_dialog = (int32_t)kTokens[946].num;
inline constexpr int32_t motion_dialogHide = (int32_t)kTokens[947].num;
inline constexpr int32_t motion_dialogScale = (int32_t)kTokens[948].num;
inline constexpr int32_t motion_dialogScrim = (int32_t)kTokens[949].num;
inline constexpr int32_t motion_panelRise = (int32_t)kTokens[950].num;
inline constexpr int32_t motion_panelInDelay = (int32_t)kTokens[951].num;
inline constexpr int32_t motion_panelIn = (int32_t)kTokens[952].num;
inline constexpr int32_t motion_panelFadeDelay = (int32_t)kTokens[953].num;
inline constexpr int32_t motion_panelFade = (int32_t)kTokens[954].num;
inline constexpr int32_t motion_panelOutLead = (int32_t)kTokens[955].num;
inline constexpr int32_t motion_panelOutSpeed = (int32_t)kTokens[956].num;
inline constexpr int32_t motion_panelOutFadeLead = (int32_t)kTokens[957].num;
inline constexpr int32_t motion_panelOutFade = (int32_t)kTokens[958].num;
inline constexpr int32_t motion_swivelIn = (int32_t)kTokens[959].num;
inline constexpr int32_t motion_swivelOut = (int32_t)kTokens[960].num;
inline constexpr int32_t motion_swivelAngle = (int32_t)kTokens[961].num;
inline constexpr int32_t motion_swivelDim = (int32_t)kTokens[962].num;
inline constexpr int32_t motion_swivelHingeY = (int32_t)kTokens[963].num;
inline constexpr int32_t motion_jumpPageOut = (int32_t)kTokens[964].num;
inline constexpr int32_t motion_jumpInDelay = (int32_t)kTokens[965].num;
inline constexpr int32_t motion_jumpRiseIn = (int32_t)kTokens[966].num;
inline constexpr int32_t motion_jumpIn = (int32_t)kTokens[967].num;
inline constexpr int32_t motion_jumpCloseRise = (int32_t)kTokens[968].num;
inline constexpr int32_t motion_jumpCloseIn = (int32_t)kTokens[969].num;
inline constexpr int32_t motion_jumpOut = (int32_t)kTokens[970].num;
inline constexpr int32_t motion_jumpPageInDelay = (int32_t)kTokens[971].num;
inline constexpr int32_t motion_jumpPageIn = (int32_t)kTokens[972].num;
inline constexpr int32_t motion_jumpScrollCut = (int32_t)kTokens[973].num;
inline constexpr int32_t motion_jumpScrollRest = (int32_t)kTokens[974].num;
inline constexpr int32_t motion_jumpScroll = (int32_t)kTokens[975].num;
inline constexpr int32_t jump_emptyAlpha = (int32_t)kTokens[976].num;
inline constexpr int32_t motion_saver = (int32_t)kTokens[977].num;
inline constexpr int32_t motion_focusAlpha = (int32_t)kTokens[978].num;
inline constexpr int32_t motion_scroll = (int32_t)kTokens[979].num;
inline constexpr int32_t motion_page = (int32_t)kTokens[980].num;
inline constexpr int32_t motion_press = (int32_t)kTokens[981].num;
inline constexpr int32_t motion_pressScale = (int32_t)kTokens[982].num;
inline constexpr int32_t motion_touchReturnDelay = (int32_t)kTokens[983].num;
inline constexpr int32_t motion_pressGlow = (int32_t)kTokens[984].num;
inline constexpr int32_t motion_flingRetention = (int32_t)kTokens[985].num;
inline constexpr int32_t motion_flingTick = (int32_t)kTokens[986].num;
inline constexpr int32_t motion_flingWindow = (int32_t)kTokens[987].num;
inline constexpr int32_t motion_flingMaxStep = (int32_t)kTokens[988].num;
inline constexpr int32_t motion_listFlingRetention = (int32_t)kTokens[989].num;
inline constexpr int32_t motion_qpFlingRetention = (int32_t)kTokens[990].num;
inline constexpr int32_t motion_qpFlingStop = (int32_t)kTokens[991].num;
inline constexpr int32_t motion_qpFlingScale = (int32_t)kTokens[992].num;
inline constexpr int32_t motion_listFlingStop = (int32_t)kTokens[993].num;
inline constexpr int32_t motion_listFlingKnee = (int32_t)kTokens[994].num;
inline constexpr int32_t motion_listFlingHardRetention = (int32_t)kTokens[995].num;
inline constexpr int32_t motion_listFlingOnsetStep = (int32_t)kTokens[996].num;
inline constexpr int32_t motion_overscrollLead = (int32_t)kTokens[997].num;
inline constexpr int32_t motion_overscrollCap = (int32_t)kTokens[998].num;
inline constexpr int32_t motion_overscrollBackQp = (int32_t)kTokens[999].num;
inline constexpr int32_t motion_overscrollReleaseQp = (int32_t)kTokens[1000].num;
inline constexpr int32_t motion_overscrollBackList = (int32_t)kTokens[1001].num;
inline constexpr int32_t motion_overscrollLand = (int32_t)kTokens[1002].num;
inline constexpr int32_t motion_toggle = (int32_t)kTokens[1003].num;
inline constexpr int32_t motion_toggleScale = (int32_t)kTokens[1004].num;
inline constexpr int32_t motion_toggleSwap = (int32_t)kTokens[1005].num;
inline constexpr int32_t motion_idle = (int32_t)kTokens[1006].num;
inline constexpr int32_t motion_idleFade = (int32_t)kTokens[1007].num;
inline constexpr int32_t motion_idleAlpha = (int32_t)kTokens[1008].num;
inline constexpr int32_t motion_progress = (int32_t)kTokens[1009].num;
inline constexpr int32_t motion_elapsedTick = (int32_t)kTokens[1010].num;
inline constexpr int32_t motion_valueChange = (int32_t)kTokens[1011].num;
inline constexpr int32_t motion_valueDip = (int32_t)kTokens[1012].num;
inline constexpr int32_t motion_pairConnectedHold = (int32_t)kTokens[1013].num;
inline constexpr int32_t motion_pulse_t1 = (int32_t)kTokens[1014].num;
inline constexpr int32_t motion_pulse_s1 = (int32_t)kTokens[1015].num;
inline constexpr int32_t motion_pulse_t2 = (int32_t)kTokens[1016].num;
inline constexpr int32_t motion_pulse_s2 = (int32_t)kTokens[1017].num;
inline constexpr int32_t motion_pulse_t3 = (int32_t)kTokens[1018].num;
inline constexpr int32_t motion_pulse_s3 = (int32_t)kTokens[1019].num;
inline constexpr int32_t motion_pulse_t4 = (int32_t)kTokens[1020].num;
inline constexpr int32_t motion_pulse_s4 = (int32_t)kTokens[1021].num;
inline constexpr int32_t motion_volumeShow = (int32_t)kTokens[1022].num;
inline constexpr int32_t motion_volumeHide = (int32_t)kTokens[1023].num;
inline constexpr int32_t motion_volumeFade = (int32_t)kTokens[1024].num;
inline constexpr int32_t motion_volumeOpen = (int32_t)kTokens[1025].num;
inline constexpr int32_t motion_volumeScrimLead = (int32_t)kTokens[1026].num;
inline constexpr int32_t motion_volumeGroup = (int32_t)kTokens[1027].num;
inline constexpr int32_t motion_volumeGroupLead = (int32_t)kTokens[1028].num;
inline constexpr int32_t motion_volumeGroupScale = (int32_t)kTokens[1029].num;
inline constexpr int32_t motion_volumeGroupFade = (int32_t)kTokens[1030].num;
inline constexpr int32_t motion_volumeNumberAt = (int32_t)kTokens[1031].num;
inline constexpr int32_t motion_volumeNumberIn = (int32_t)kTokens[1032].num;
inline constexpr int32_t motion_volumeExitAt = (int32_t)kTokens[1033].num;
inline constexpr int32_t motion_volumeExitIn = (int32_t)kTokens[1034].num;
inline constexpr int32_t motion_volumeTextAt = (int32_t)kTokens[1035].num;
inline constexpr int32_t motion_volumeTextSlide = (int32_t)kTokens[1036].num;
inline constexpr int32_t motion_volumeTextShift = (int32_t)kTokens[1037].num;
inline constexpr int32_t motion_volumeTextFadeAt = (int32_t)kTokens[1038].num;
inline constexpr int32_t motion_volumeTextFadeIn = (int32_t)kTokens[1039].num;
inline constexpr int32_t motion_volumeTextOut = (int32_t)kTokens[1040].num;
inline constexpr int32_t motion_volumeTextOutFade = (int32_t)kTokens[1041].num;
inline constexpr int32_t motion_volumeTextInAt = (int32_t)kTokens[1042].num;
inline constexpr int32_t motion_volumeTextIn = (int32_t)kTokens[1043].num;
inline constexpr int32_t motion_volumeTextInFade = (int32_t)kTokens[1044].num;
inline constexpr int32_t motion_volumeTextOutShift = (int32_t)kTokens[1045].num;
inline constexpr int32_t motion_volumeTextInShift = (int32_t)kTokens[1046].num;
inline constexpr int32_t motion_volumeTextTitleOut = (int32_t)kTokens[1047].num;
inline constexpr int32_t motion_volumeTextTitleIn = (int32_t)kTokens[1048].num;
inline constexpr int32_t motion_volumeOpenEnd = (int32_t)kTokens[1049].num;
inline constexpr int32_t motion_volumeCloseSlowK = (int32_t)kTokens[1050].num;
inline constexpr int32_t motion_volumeCloseK = (int32_t)kTokens[1051].num;
inline constexpr int32_t motion_volumeCloseSize = (int32_t)kTokens[1052].num;
inline constexpr int32_t motion_volumeNumberHold = (int32_t)kTokens[1053].num;
inline constexpr int32_t motion_volumeNumberFade = (int32_t)kTokens[1054].num;
inline constexpr int32_t motion_volumeNumberBack = (int32_t)kTokens[1055].num;
inline constexpr int32_t motion_seekNumberBack = (int32_t)kTokens[1056].num;
inline constexpr int32_t motion_volumeRestHold = (int32_t)kTokens[1057].num;
inline constexpr int32_t motion_volumeRestSlow = (int32_t)kTokens[1058].num;
inline constexpr int32_t motion_volumeRestLevel = (int32_t)kTokens[1059].num;
inline constexpr int32_t motion_volumeRestFast = (int32_t)kTokens[1060].num;
inline constexpr int32_t motion_volumeScrimOut = (int32_t)kTokens[1061].num;
inline constexpr int32_t motion_volumeTouchClose = (int32_t)kTokens[1062].num;
inline constexpr int32_t motion_volumeTouchScrim = (int32_t)kTokens[1063].num;
inline constexpr int32_t motion_volumeTouchScrimLead = (int32_t)kTokens[1064].num;
inline constexpr int32_t motion_volumePressOff = (int32_t)kTokens[1065].num;
inline constexpr int32_t motion_seekReadoutIn = (int32_t)kTokens[1066].num;
inline constexpr int32_t motion_volumeTiltIn = (int32_t)kTokens[1067].num;
inline constexpr int32_t motion_volumeTiltInLead = (int32_t)kTokens[1068].num;
inline constexpr int32_t motion_volumeTiltReturn = (int32_t)kTokens[1069].num;
inline constexpr int32_t motion_volumeTiltTapLevel = (int32_t)kTokens[1070].num;
inline constexpr int32_t motion_volumeTiltTapHold = (int32_t)kTokens[1071].num;
inline constexpr int32_t motion_volumeTiltEye = (int32_t)kTokens[1072].num;
inline constexpr int32_t motion_toastHold = (int32_t)kTokens[1073].num;
inline constexpr int32_t motion_toastOut = (int32_t)kTokens[1074].num;
inline constexpr int32_t motion_toastOutAt = (int32_t)kTokens[1075].num;
inline constexpr int32_t motion_toastOutMove = (int32_t)kTokens[1076].num;
inline constexpr int32_t motion_toastOutMoveAt = (int32_t)kTokens[1077].num;
inline constexpr int32_t motion_toastTravel = (int32_t)kTokens[1078].num;
inline constexpr int32_t motion_toastRise = (int32_t)kTokens[1079].num;
inline constexpr int32_t motion_lyricSlide = (int32_t)kTokens[1080].num;
inline constexpr int32_t motion_listChange = (int32_t)kTokens[1081].num;
inline constexpr int32_t motion_listChangeShift = (int32_t)kTokens[1082].num;
inline constexpr int32_t motion_saverWordDelayMin = (int32_t)kTokens[1083].num;
inline constexpr int32_t motion_saverWordDelayMax = (int32_t)kTokens[1084].num;
inline constexpr int32_t motion_saverWordEntry = (int32_t)kTokens[1085].num;
inline constexpr int32_t motion_saverWordEntryShift = (int32_t)kTokens[1086].num;
inline constexpr int32_t motion_saverWordFadeIn = (int32_t)kTokens[1087].num;
inline constexpr int32_t mvLyric = (int32_t)kTokens[1088].num;
inline constexpr int32_t mvChorus = (int32_t)kTokens[1089].num;
inline constexpr int32_t mvBigMax = (int32_t)kTokens[1090].num;
inline constexpr int32_t mvBigRows = (int32_t)kTokens[1091].num;
inline constexpr int32_t mvBigBand = (int32_t)kTokens[1092].num;
inline constexpr int32_t mvLead = (int32_t)kTokens[1093].num;
inline constexpr int32_t mvLeadGap = (int32_t)kTokens[1094].num;
inline constexpr int32_t mvBigY = (int32_t)kTokens[1095].num;
inline constexpr int32_t mvSmallY = (int32_t)kTokens[1096].num;
inline constexpr int32_t mvWiden = (int32_t)kTokens[1097].num;
inline constexpr int32_t motion_mvWiden = (int32_t)kTokens[1098].num;
inline constexpr int32_t mvSub = (int32_t)kTokens[1099].num;
inline constexpr int32_t mvStep = (int32_t)kTokens[1100].num;
inline constexpr int32_t mvVertTrack = (int32_t)kTokens[1101].num;
inline constexpr int32_t mvBlockX = (int32_t)kTokens[1102].num;
inline constexpr int32_t mvBlockY = (int32_t)kTokens[1103].num;
inline constexpr int32_t mvRule = (int32_t)kTokens[1104].num;
inline constexpr int32_t mvRuleGap = (int32_t)kTokens[1105].num;
inline constexpr int32_t mvRuleOver = (int32_t)kTokens[1106].num;
inline constexpr int32_t mvRuleA = (int32_t)kTokens[1107].num;
inline constexpr int32_t mvCard = (int32_t)kTokens[1108].num;
inline constexpr int32_t mvCardTracking = (int32_t)kTokens[1109].num;
inline constexpr int32_t mvCardRule = (int32_t)kTokens[1110].num;
inline constexpr int32_t mvCardNameTracking = (int32_t)kTokens[1111].num;
inline constexpr int32_t mvCardY = (int32_t)kTokens[1112].num;
inline constexpr int32_t mvPillPadX = (int32_t)kTokens[1113].num;
inline constexpr int32_t mvPillPadY = (int32_t)kTokens[1114].num;
inline constexpr int32_t motion_mvCardFade = (int32_t)kTokens[1115].num;
inline constexpr int32_t motion_mvPageFloor = (int32_t)kTokens[1116].num;
inline constexpr int32_t motion_mvStagger = (int32_t)kTokens[1117].num;
inline constexpr int32_t motion_mvLeadStep = (int32_t)kTokens[1118].num;
inline constexpr int32_t motion_mvLeadType = (int32_t)kTokens[1119].num;
inline constexpr int32_t mvSpread = (int32_t)kTokens[1120].num;
inline constexpr int32_t mvDenseSpread = (int32_t)kTokens[1121].num;
inline constexpr int32_t mvScatter = (int32_t)kTokens[1122].num;
inline constexpr int32_t motion_mvScatterIn = (int32_t)kTokens[1123].num;
inline constexpr int32_t motion_mvScatterMove = (int32_t)kTokens[1124].num;
inline constexpr int32_t motion_mvSmallIn = (int32_t)kTokens[1125].num;
inline constexpr int32_t motion_mvOut = (int32_t)kTokens[1126].num;
inline constexpr int32_t motion_mvOverlap = (int32_t)kTokens[1127].num;
inline constexpr int32_t mvZoom = (int32_t)kTokens[1128].num;
inline constexpr int32_t motion_mvGap = (int32_t)kTokens[1129].num;
inline constexpr int32_t mvGapPull = (int32_t)kTokens[1130].num;
inline constexpr int32_t motion_mvCut = (int32_t)kTokens[1131].num;
inline constexpr int32_t motion_mvShotMin = (int32_t)kTokens[1132].num;
inline constexpr int32_t motion_mvShotMax = (int32_t)kTokens[1133].num;
inline constexpr int32_t mvShotApart = (int32_t)kTokens[1134].num;
inline constexpr int32_t mvShotOverlap = (int32_t)kTokens[1135].num;
inline constexpr int32_t motion_mvLineless = (int32_t)kTokens[1136].num;
inline constexpr int32_t motion_mvGapShot = (int32_t)kTokens[1137].num;
inline constexpr int32_t motion_mvOpen = (int32_t)kTokens[1138].num;
inline constexpr int32_t mvHoldPan = (int32_t)kTokens[1139].num;
inline constexpr int32_t mvPanRamp = (int32_t)kTokens[1140].num;
inline constexpr int32_t motion_mvPanRamp = (int32_t)kTokens[1141].num;
inline constexpr int32_t motion_mvFacePan = (int32_t)kTokens[1142].num;
inline constexpr int32_t mvFaceCap = (int32_t)kTokens[1143].num;
inline constexpr int32_t mvReframe = (int32_t)kTokens[1144].num;
inline constexpr int32_t motion_mvReframe = (int32_t)kTokens[1145].num;
inline constexpr int32_t motion_mvReframeEnd = (int32_t)kTokens[1146].num;
inline constexpr int32_t mvTilt = (int32_t)kTokens[1147].num;
inline constexpr int32_t motion_mvTilt = (int32_t)kTokens[1148].num;
inline constexpr int32_t mvRoll = (int32_t)kTokens[1149].num;
inline constexpr int32_t motion_mvRoll = (int32_t)kTokens[1150].num;
inline constexpr int32_t motion_mvDense = (int32_t)kTokens[1151].num;
inline constexpr int32_t mvChorusRun = (int32_t)kTokens[1152].num;
inline constexpr int32_t mvBlurLevels = (int32_t)kTokens[1153].num;
inline constexpr int32_t mvBlur = (int32_t)kTokens[1154].num;
inline constexpr uint32_t color_mvWhite = (uint32_t)kTokens[1155].num;
inline constexpr int32_t mvDarkL = (int32_t)kTokens[1156].num;
inline constexpr int32_t mvDarkFlat = (int32_t)kTokens[1157].num;
inline constexpr int32_t mvDarkC = (int32_t)kTokens[1158].num;
inline constexpr int32_t mvDarkCOver = (int32_t)kTokens[1159].num;
inline constexpr int32_t mvHueC = (int32_t)kTokens[1160].num;
inline constexpr int32_t mvHueRamp = (int32_t)kTokens[1161].num;
inline constexpr int32_t mvHueShare = (int32_t)kTokens[1162].num;
inline constexpr int32_t mvHueShareMin = (int32_t)kTokens[1163].num;
inline constexpr int32_t mvPanelC = (int32_t)kTokens[1164].num;
inline constexpr int32_t mvPageC = (int32_t)kTokens[1165].num;
inline constexpr int32_t mvPageL = (int32_t)kTokens[1166].num;
inline constexpr int32_t mvPageLMax = (int32_t)kTokens[1167].num;
inline constexpr int32_t mvRimC = (int32_t)kTokens[1168].num;
inline constexpr int32_t mvDarkL0 = (int32_t)kTokens[1169].num;
inline constexpr int32_t mvDarkMin = (int32_t)kTokens[1170].num;
inline constexpr int32_t mvDarkStep = (int32_t)kTokens[1171].num;
inline constexpr int32_t mvContrast = (int32_t)kTokens[1172].num;
inline constexpr int32_t mvHalo = (int32_t)kTokens[1173].num;
inline constexpr int32_t mvHaloFade = (int32_t)kTokens[1174].num;
inline constexpr int32_t mvHaloDark = (int32_t)kTokens[1175].num;
inline constexpr int32_t mvLegible = (int32_t)kTokens[1176].num;
inline constexpr int32_t mvLegibleA = (int32_t)kTokens[1177].num;
inline constexpr int32_t mvGrid = (int32_t)kTokens[1178].num;
inline constexpr int32_t mvBands = (int32_t)kTokens[1179].num;
inline constexpr int32_t mvFlash = (int32_t)kTokens[1180].num;
inline constexpr int32_t motion_mvFlashUp = (int32_t)kTokens[1181].num;
inline constexpr int32_t motion_mvFlashHold = (int32_t)kTokens[1182].num;
inline constexpr int32_t motion_mvFlashDown = (int32_t)kTokens[1183].num;
inline constexpr int32_t motion_mvExpoE1 = (int32_t)kTokens[1184].num;
inline constexpr int32_t mvExpoE1G = (int32_t)kTokens[1185].num;
inline constexpr int32_t mvExpoE1L = (int32_t)kTokens[1186].num;
inline constexpr int32_t motion_mvExpoE2 = (int32_t)kTokens[1187].num;
inline constexpr int32_t mvExpoE2G = (int32_t)kTokens[1188].num;
inline constexpr int32_t mvExpoE2L = (int32_t)kTokens[1189].num;
inline constexpr int32_t motion_mvExpoE3 = (int32_t)kTokens[1190].num;
inline constexpr int32_t mvExpoE3G = (int32_t)kTokens[1191].num;
inline constexpr int32_t mvExpoE3L = (int32_t)kTokens[1192].num;
inline constexpr int32_t motion_mvExpoE4 = (int32_t)kTokens[1193].num;
inline constexpr int32_t mvExpoE4G = (int32_t)kTokens[1194].num;
inline constexpr int32_t mvExpoE4L = (int32_t)kTokens[1195].num;
inline constexpr int32_t motion_mvExpoE5 = (int32_t)kTokens[1196].num;
inline constexpr int32_t mvExpoE5G = (int32_t)kTokens[1197].num;
inline constexpr int32_t mvExpoE5L = (int32_t)kTokens[1198].num;
inline constexpr int32_t motion_mvExpoE6 = (int32_t)kTokens[1199].num;
inline constexpr int32_t mvExpoE6G = (int32_t)kTokens[1200].num;
inline constexpr int32_t mvExpoE6L = (int32_t)kTokens[1201].num;
inline constexpr int32_t motion_mvExpoE7 = (int32_t)kTokens[1202].num;
inline constexpr int32_t mvExpoE7G = (int32_t)kTokens[1203].num;
inline constexpr int32_t mvExpoE7L = (int32_t)kTokens[1204].num;
inline constexpr int32_t motion_mvExpoE8 = (int32_t)kTokens[1205].num;
inline constexpr int32_t mvExpoE8G = (int32_t)kTokens[1206].num;
inline constexpr int32_t mvExpoE8L = (int32_t)kTokens[1207].num;
inline constexpr int32_t motion_mvExpoE9 = (int32_t)kTokens[1208].num;
inline constexpr int32_t mvExpoE9G = (int32_t)kTokens[1209].num;
inline constexpr int32_t mvExpoE9L = (int32_t)kTokens[1210].num;
inline constexpr int32_t motion_mvExpoS1 = (int32_t)kTokens[1211].num;
inline constexpr int32_t mvExpoS1G = (int32_t)kTokens[1212].num;
inline constexpr int32_t mvExpoS1L = (int32_t)kTokens[1213].num;
inline constexpr int32_t motion_mvExpoS2 = (int32_t)kTokens[1214].num;
inline constexpr int32_t mvExpoS2G = (int32_t)kTokens[1215].num;
inline constexpr int32_t mvExpoS2L = (int32_t)kTokens[1216].num;
inline constexpr int32_t motion_mvExpoS3 = (int32_t)kTokens[1217].num;
inline constexpr int32_t mvExpoS3G = (int32_t)kTokens[1218].num;
inline constexpr int32_t mvExpoS3L = (int32_t)kTokens[1219].num;
inline constexpr int32_t motion_mvExpoS4 = (int32_t)kTokens[1220].num;
inline constexpr int32_t mvExpoS4G = (int32_t)kTokens[1221].num;
inline constexpr int32_t mvExpoS4L = (int32_t)kTokens[1222].num;
inline constexpr int32_t motion_mvExpoS5 = (int32_t)kTokens[1223].num;
inline constexpr int32_t mvExpoS5G = (int32_t)kTokens[1224].num;
inline constexpr int32_t mvExpoS5L = (int32_t)kTokens[1225].num;
inline constexpr int32_t motion_mvExpoS6 = (int32_t)kTokens[1226].num;
inline constexpr int32_t mvExpoS6G = (int32_t)kTokens[1227].num;
inline constexpr int32_t mvExpoS6L = (int32_t)kTokens[1228].num;
inline constexpr int32_t motion_mvExpoS7 = (int32_t)kTokens[1229].num;
inline constexpr int32_t mvExpoS7G = (int32_t)kTokens[1230].num;
inline constexpr int32_t mvExpoS7L = (int32_t)kTokens[1231].num;
inline constexpr int32_t motion_mvExpoS8 = (int32_t)kTokens[1232].num;
inline constexpr int32_t mvExpoS8G = (int32_t)kTokens[1233].num;
inline constexpr int32_t mvExpoS8L = (int32_t)kTokens[1234].num;
inline constexpr int32_t motion_mvExpoS9 = (int32_t)kTokens[1235].num;
inline constexpr int32_t mvExpoS9G = (int32_t)kTokens[1236].num;
inline constexpr int32_t mvExpoS9L = (int32_t)kTokens[1237].num;
inline constexpr int32_t motion_mvExpoS10 = (int32_t)kTokens[1238].num;
inline constexpr int32_t mvExpoS10G = (int32_t)kTokens[1239].num;
inline constexpr int32_t mvExpoS10L = (int32_t)kTokens[1240].num;
inline constexpr int32_t motion_mvExpoC1 = (int32_t)kTokens[1241].num;
inline constexpr int32_t mvExpoC1G = (int32_t)kTokens[1242].num;
inline constexpr int32_t mvExpoC1L = (int32_t)kTokens[1243].num;
inline constexpr int32_t motion_mvExpoC2 = (int32_t)kTokens[1244].num;
inline constexpr int32_t mvExpoC2G = (int32_t)kTokens[1245].num;
inline constexpr int32_t mvExpoC2L = (int32_t)kTokens[1246].num;
inline constexpr int32_t motion_mvExpoC3 = (int32_t)kTokens[1247].num;
inline constexpr int32_t mvExpoC3G = (int32_t)kTokens[1248].num;
inline constexpr int32_t mvExpoC3L = (int32_t)kTokens[1249].num;
inline constexpr int32_t motion_mvExpoC4 = (int32_t)kTokens[1250].num;
inline constexpr int32_t mvExpoC4G = (int32_t)kTokens[1251].num;
inline constexpr int32_t mvExpoC4L = (int32_t)kTokens[1252].num;
inline constexpr int32_t motion_mvExpoC5 = (int32_t)kTokens[1253].num;
inline constexpr int32_t mvExpoC5G = (int32_t)kTokens[1254].num;
inline constexpr int32_t mvExpoC5L = (int32_t)kTokens[1255].num;
inline constexpr int32_t motion_mvExpoC6 = (int32_t)kTokens[1256].num;
inline constexpr int32_t mvExpoC6G = (int32_t)kTokens[1257].num;
inline constexpr int32_t mvExpoC6L = (int32_t)kTokens[1258].num;
inline constexpr int32_t motion_mvExpoC7 = (int32_t)kTokens[1259].num;
inline constexpr int32_t mvExpoC7G = (int32_t)kTokens[1260].num;
inline constexpr int32_t mvExpoC7L = (int32_t)kTokens[1261].num;
inline constexpr int32_t motion_mvExpoC8 = (int32_t)kTokens[1262].num;
inline constexpr int32_t mvExpoC8G = (int32_t)kTokens[1263].num;
inline constexpr int32_t mvExpoC8L = (int32_t)kTokens[1264].num;
inline constexpr int32_t motion_mvExpoC9 = (int32_t)kTokens[1265].num;
inline constexpr int32_t mvExpoC9G = (int32_t)kTokens[1266].num;
inline constexpr int32_t mvExpoC9L = (int32_t)kTokens[1267].num;
inline constexpr int32_t motion_mvExpoG1 = (int32_t)kTokens[1268].num;
inline constexpr int32_t mvExpoG1G = (int32_t)kTokens[1269].num;
inline constexpr int32_t mvExpoG1L = (int32_t)kTokens[1270].num;
inline constexpr int32_t motion_mvExpoG2 = (int32_t)kTokens[1271].num;
inline constexpr int32_t mvExpoG2G = (int32_t)kTokens[1272].num;
inline constexpr int32_t mvExpoG2L = (int32_t)kTokens[1273].num;
inline constexpr int32_t motion_mvExpoG3 = (int32_t)kTokens[1274].num;
inline constexpr int32_t mvExpoG3G = (int32_t)kTokens[1275].num;
inline constexpr int32_t mvExpoG3L = (int32_t)kTokens[1276].num;
inline constexpr int32_t motion_mvExpoG4 = (int32_t)kTokens[1277].num;
inline constexpr int32_t mvExpoG4G = (int32_t)kTokens[1278].num;
inline constexpr int32_t mvExpoG4L = (int32_t)kTokens[1279].num;
inline constexpr int32_t motion_mvExpoG5 = (int32_t)kTokens[1280].num;
inline constexpr int32_t mvExpoG5G = (int32_t)kTokens[1281].num;
inline constexpr int32_t mvExpoG5L = (int32_t)kTokens[1282].num;
inline constexpr int32_t motion_mvExpoG6 = (int32_t)kTokens[1283].num;
inline constexpr int32_t mvExpoG6G = (int32_t)kTokens[1284].num;
inline constexpr int32_t mvExpoG6L = (int32_t)kTokens[1285].num;
inline constexpr int32_t motion_mvExpoG7 = (int32_t)kTokens[1286].num;
inline constexpr int32_t mvExpoG7G = (int32_t)kTokens[1287].num;
inline constexpr int32_t mvExpoG7L = (int32_t)kTokens[1288].num;
inline constexpr int32_t motion_mvShotMix = (int32_t)kTokens[1289].num;
inline constexpr int32_t motion_mvShotInE = (int32_t)kTokens[1290].num;
inline constexpr int32_t motion_mvShotInS = (int32_t)kTokens[1291].num;
inline constexpr int32_t mvVignetteY = (int32_t)kTokens[1292].num;
inline constexpr int32_t mvVignetteYA = (int32_t)kTokens[1293].num;
inline constexpr int32_t mvVignetteX = (int32_t)kTokens[1294].num;
inline constexpr int32_t mvVignetteXA = (int32_t)kTokens[1295].num;
inline constexpr int32_t mvLeakA = (int32_t)kTokens[1296].num;
inline constexpr int32_t motion_mvLeak = (int32_t)kTokens[1297].num;
inline constexpr int32_t mvGrainA = (int32_t)kTokens[1298].num;
inline constexpr int32_t motion_mvGrainStep = (int32_t)kTokens[1299].num;
inline constexpr int32_t mvGrainEvery = (int32_t)kTokens[1300].num;
inline constexpr int32_t mvGrainLo = (int32_t)kTokens[1301].num;
inline constexpr int32_t mvLeakW = (int32_t)kTokens[1302].num;
inline constexpr int32_t mvLeakH = (int32_t)kTokens[1303].num;
inline constexpr int32_t mvLeakX = (int32_t)kTokens[1304].num;
inline constexpr int32_t mvLeakSwing = (int32_t)kTokens[1305].num;
inline constexpr int32_t mvLeakY = (int32_t)kTokens[1306].num;
inline constexpr int32_t mvSubject = (int32_t)kTokens[1307].num;
inline constexpr int32_t mvBandCol = (int32_t)kTokens[1308].num;
inline constexpr int32_t mvCardGap = (int32_t)kTokens[1309].num;
inline constexpr int32_t saverGiant = (int32_t)kTokens[1310].num;
inline constexpr int32_t saverGiantDigits = (int32_t)kTokens[1311].num;
inline constexpr int32_t saverGiantCjk = (int32_t)kTokens[1312].num;
inline constexpr int32_t saverLarge = (int32_t)kTokens[1313].num;
inline constexpr int32_t saverLargeBlack = (int32_t)kTokens[1314].num;
inline constexpr int32_t saverLargeCjk = (int32_t)kTokens[1315].num;
inline constexpr int32_t saverDigits = (int32_t)kTokens[1316].num;
inline constexpr int32_t saverRow = (int32_t)kTokens[1317].num;
inline constexpr int32_t saverRowE = (int32_t)kTokens[1318].num;
inline constexpr int32_t saverSmall = (int32_t)kTokens[1319].num;
inline constexpr int32_t saverSmallE = (int32_t)kTokens[1320].num;
inline constexpr int32_t saverB1Size = (int32_t)kTokens[1321].num;
inline constexpr int32_t saverD4Size = (int32_t)kTokens[1322].num;
inline constexpr int32_t saverF2Size = (int32_t)kTokens[1323].num;
inline constexpr int32_t saverS1Size = (int32_t)kTokens[1324].num;
inline constexpr int32_t saverS4Size = (int32_t)kTokens[1325].num;
inline constexpr int32_t saverS5Size = (int32_t)kTokens[1326].num;
inline constexpr int32_t saverTileA5 = (int32_t)kTokens[1327].num;
inline constexpr int32_t saverTileB5 = (int32_t)kTokens[1328].num;
inline constexpr int32_t saverTileB7 = (int32_t)kTokens[1329].num;
inline constexpr int32_t saverTileD5 = (int32_t)kTokens[1330].num;
inline constexpr int32_t saverTileD6 = (int32_t)kTokens[1331].num;
inline constexpr int32_t saverTileE5 = (int32_t)kTokens[1332].num;
inline constexpr int32_t saverTileE5Tall = (int32_t)kTokens[1333].num;
inline constexpr int32_t saverTileF4 = (int32_t)kTokens[1334].num;
inline constexpr int32_t saverTileH1 = (int32_t)kTokens[1335].num;
inline constexpr int32_t saverTileH7 = (int32_t)kTokens[1336].num;
inline constexpr int32_t saverTileS3 = (int32_t)kTokens[1337].num;
inline constexpr int32_t saverTileS = (int32_t)kTokens[1338].num;
inline constexpr int32_t saverTileM = (int32_t)kTokens[1339].num;
inline constexpr int32_t saverTileL = (int32_t)kTokens[1340].num;
inline constexpr int32_t saverTileK3 = (int32_t)kTokens[1341].num;
inline constexpr int32_t saverTileK6 = (int32_t)kTokens[1342].num;
inline constexpr int32_t saverTileP4 = (int32_t)kTokens[1343].num;
inline constexpr int32_t saverTileR4 = (int32_t)kTokens[1344].num;
inline constexpr int32_t saverTileS6 = (int32_t)kTokens[1345].num;
inline constexpr int32_t saverR1Size = (int32_t)kTokens[1346].num;
inline constexpr int32_t saverR3Size = (int32_t)kTokens[1347].num;
inline constexpr int32_t motion_saverA1Speed = (int32_t)kTokens[1348].num;
inline constexpr int32_t motion_saverA1In = (int32_t)kTokens[1349].num;
inline constexpr int32_t motion_saverA1Whoosh = (int32_t)kTokens[1350].num;
inline constexpr int32_t motion_saverA2Speed = (int32_t)kTokens[1351].num;
inline constexpr int32_t motion_saverA2In = (int32_t)kTokens[1352].num;
inline constexpr int32_t motion_saverA2Whoosh = (int32_t)kTokens[1353].num;
inline constexpr int32_t motion_saverA3Speed = (int32_t)kTokens[1354].num;
inline constexpr int32_t motion_saverA3In = (int32_t)kTokens[1355].num;
inline constexpr int32_t motion_saverA3Whoosh = (int32_t)kTokens[1356].num;
inline constexpr int32_t motion_saverA4Speed = (int32_t)kTokens[1357].num;
inline constexpr int32_t motion_saverA4In = (int32_t)kTokens[1358].num;
inline constexpr int32_t motion_saverA4Whoosh = (int32_t)kTokens[1359].num;
inline constexpr int32_t motion_saverA5Speed = (int32_t)kTokens[1360].num;
inline constexpr int32_t motion_saverA5In = (int32_t)kTokens[1361].num;
inline constexpr int32_t motion_saverA5Whoosh = (int32_t)kTokens[1362].num;
inline constexpr int32_t motion_saverA6Speed = (int32_t)kTokens[1363].num;
inline constexpr int32_t motion_saverA6In = (int32_t)kTokens[1364].num;
inline constexpr int32_t motion_saverA6Whoosh = (int32_t)kTokens[1365].num;
inline constexpr int32_t motion_saverA7Speed = (int32_t)kTokens[1366].num;
inline constexpr int32_t motion_saverA7In = (int32_t)kTokens[1367].num;
inline constexpr int32_t motion_saverA7Whoosh = (int32_t)kTokens[1368].num;
inline constexpr int32_t motion_saverA8Speed = (int32_t)kTokens[1369].num;
inline constexpr int32_t motion_saverA8In = (int32_t)kTokens[1370].num;
inline constexpr int32_t motion_saverA8Whoosh = (int32_t)kTokens[1371].num;
inline constexpr int32_t motion_saverB1Speed = (int32_t)kTokens[1372].num;
inline constexpr int32_t motion_saverB1In = (int32_t)kTokens[1373].num;
inline constexpr int32_t motion_saverB1Whoosh = (int32_t)kTokens[1374].num;
inline constexpr int32_t motion_saverB2Speed = (int32_t)kTokens[1375].num;
inline constexpr int32_t motion_saverB2In = (int32_t)kTokens[1376].num;
inline constexpr int32_t motion_saverB2Whoosh = (int32_t)kTokens[1377].num;
inline constexpr int32_t motion_saverB3Speed = (int32_t)kTokens[1378].num;
inline constexpr int32_t motion_saverB3In = (int32_t)kTokens[1379].num;
inline constexpr int32_t motion_saverB3Whoosh = (int32_t)kTokens[1380].num;
inline constexpr int32_t motion_saverB4Speed = (int32_t)kTokens[1381].num;
inline constexpr int32_t motion_saverB4In = (int32_t)kTokens[1382].num;
inline constexpr int32_t motion_saverB4Whoosh = (int32_t)kTokens[1383].num;
inline constexpr int32_t motion_saverB5Speed = (int32_t)kTokens[1384].num;
inline constexpr int32_t motion_saverB5In = (int32_t)kTokens[1385].num;
inline constexpr int32_t motion_saverB5Whoosh = (int32_t)kTokens[1386].num;
inline constexpr int32_t motion_saverB6Speed = (int32_t)kTokens[1387].num;
inline constexpr int32_t motion_saverB6In = (int32_t)kTokens[1388].num;
inline constexpr int32_t motion_saverB6Whoosh = (int32_t)kTokens[1389].num;
inline constexpr int32_t motion_saverB7Speed = (int32_t)kTokens[1390].num;
inline constexpr int32_t motion_saverB7In = (int32_t)kTokens[1391].num;
inline constexpr int32_t motion_saverB7Whoosh = (int32_t)kTokens[1392].num;
inline constexpr int32_t motion_saverD1Speed = (int32_t)kTokens[1393].num;
inline constexpr int32_t motion_saverD1In = (int32_t)kTokens[1394].num;
inline constexpr int32_t motion_saverD1Whoosh = (int32_t)kTokens[1395].num;
inline constexpr int32_t motion_saverD2Speed = (int32_t)kTokens[1396].num;
inline constexpr int32_t motion_saverD2In = (int32_t)kTokens[1397].num;
inline constexpr int32_t motion_saverD2Whoosh = (int32_t)kTokens[1398].num;
inline constexpr int32_t motion_saverD3Speed = (int32_t)kTokens[1399].num;
inline constexpr int32_t motion_saverD3In = (int32_t)kTokens[1400].num;
inline constexpr int32_t motion_saverD3Whoosh = (int32_t)kTokens[1401].num;
inline constexpr int32_t motion_saverD4Speed = (int32_t)kTokens[1402].num;
inline constexpr int32_t motion_saverD4In = (int32_t)kTokens[1403].num;
inline constexpr int32_t motion_saverD4Whoosh = (int32_t)kTokens[1404].num;
inline constexpr int32_t motion_saverD5Speed = (int32_t)kTokens[1405].num;
inline constexpr int32_t motion_saverD5In = (int32_t)kTokens[1406].num;
inline constexpr int32_t motion_saverD5Whoosh = (int32_t)kTokens[1407].num;
inline constexpr int32_t motion_saverD6Speed = (int32_t)kTokens[1408].num;
inline constexpr int32_t motion_saverD6In = (int32_t)kTokens[1409].num;
inline constexpr int32_t motion_saverD6Whoosh = (int32_t)kTokens[1410].num;
inline constexpr int32_t motion_saverE1Speed = (int32_t)kTokens[1411].num;
inline constexpr int32_t motion_saverE1In = (int32_t)kTokens[1412].num;
inline constexpr int32_t motion_saverE1Whoosh = (int32_t)kTokens[1413].num;
inline constexpr int32_t motion_saverE2Speed = (int32_t)kTokens[1414].num;
inline constexpr int32_t motion_saverE2In = (int32_t)kTokens[1415].num;
inline constexpr int32_t motion_saverE2Whoosh = (int32_t)kTokens[1416].num;
inline constexpr int32_t motion_saverE3Speed = (int32_t)kTokens[1417].num;
inline constexpr int32_t motion_saverE3In = (int32_t)kTokens[1418].num;
inline constexpr int32_t motion_saverE3Whoosh = (int32_t)kTokens[1419].num;
inline constexpr int32_t motion_saverE4Speed = (int32_t)kTokens[1420].num;
inline constexpr int32_t motion_saverE4In = (int32_t)kTokens[1421].num;
inline constexpr int32_t motion_saverE4Whoosh = (int32_t)kTokens[1422].num;
inline constexpr int32_t motion_saverE5Speed = (int32_t)kTokens[1423].num;
inline constexpr int32_t motion_saverE5In = (int32_t)kTokens[1424].num;
inline constexpr int32_t motion_saverE5Whoosh = (int32_t)kTokens[1425].num;
inline constexpr int32_t motion_saverE5On = (int32_t)kTokens[1426].num;
inline constexpr int32_t motion_saverE5Off = (int32_t)kTokens[1427].num;
inline constexpr int32_t motion_saverF1Speed = (int32_t)kTokens[1428].num;
inline constexpr int32_t motion_saverF1In = (int32_t)kTokens[1429].num;
inline constexpr int32_t motion_saverF1Whoosh = (int32_t)kTokens[1430].num;
inline constexpr int32_t motion_saverF2Speed = (int32_t)kTokens[1431].num;
inline constexpr int32_t motion_saverF2In = (int32_t)kTokens[1432].num;
inline constexpr int32_t motion_saverF2Whoosh = (int32_t)kTokens[1433].num;
inline constexpr int32_t motion_saverF3Speed = (int32_t)kTokens[1434].num;
inline constexpr int32_t motion_saverF3In = (int32_t)kTokens[1435].num;
inline constexpr int32_t motion_saverF3Whoosh = (int32_t)kTokens[1436].num;
inline constexpr int32_t motion_saverF4Speed = (int32_t)kTokens[1437].num;
inline constexpr int32_t motion_saverF4In = (int32_t)kTokens[1438].num;
inline constexpr int32_t motion_saverF4Whoosh = (int32_t)kTokens[1439].num;
inline constexpr int32_t motion_saverF5Speed = (int32_t)kTokens[1440].num;
inline constexpr int32_t motion_saverF5In = (int32_t)kTokens[1441].num;
inline constexpr int32_t motion_saverF5Whoosh = (int32_t)kTokens[1442].num;
inline constexpr int32_t motion_saverH1Speed = (int32_t)kTokens[1443].num;
inline constexpr int32_t motion_saverH1In = (int32_t)kTokens[1444].num;
inline constexpr int32_t motion_saverH1Whoosh = (int32_t)kTokens[1445].num;
inline constexpr int32_t motion_saverH3Speed = (int32_t)kTokens[1446].num;
inline constexpr int32_t motion_saverH3In = (int32_t)kTokens[1447].num;
inline constexpr int32_t motion_saverH3Whoosh = (int32_t)kTokens[1448].num;
inline constexpr int32_t motion_saverH4Speed = (int32_t)kTokens[1449].num;
inline constexpr int32_t motion_saverH4In = (int32_t)kTokens[1450].num;
inline constexpr int32_t motion_saverH4Whoosh = (int32_t)kTokens[1451].num;
inline constexpr int32_t motion_saverH5Speed = (int32_t)kTokens[1452].num;
inline constexpr int32_t motion_saverH5In = (int32_t)kTokens[1453].num;
inline constexpr int32_t motion_saverH5Whoosh = (int32_t)kTokens[1454].num;
inline constexpr int32_t motion_saverH6Speed = (int32_t)kTokens[1455].num;
inline constexpr int32_t motion_saverH6In = (int32_t)kTokens[1456].num;
inline constexpr int32_t motion_saverH6Whoosh = (int32_t)kTokens[1457].num;
inline constexpr int32_t motion_saverH7Speed = (int32_t)kTokens[1458].num;
inline constexpr int32_t motion_saverH7In = (int32_t)kTokens[1459].num;
inline constexpr int32_t motion_saverH7Whoosh = (int32_t)kTokens[1460].num;
inline constexpr int32_t motion_saverH8Speed = (int32_t)kTokens[1461].num;
inline constexpr int32_t motion_saverH8In = (int32_t)kTokens[1462].num;
inline constexpr int32_t motion_saverH8Whoosh = (int32_t)kTokens[1463].num;
inline constexpr int32_t motion_saverS1Speed = (int32_t)kTokens[1464].num;
inline constexpr int32_t motion_saverS1In = (int32_t)kTokens[1465].num;
inline constexpr int32_t motion_saverS1Whoosh = (int32_t)kTokens[1466].num;
inline constexpr int32_t motion_saverS2Speed = (int32_t)kTokens[1467].num;
inline constexpr int32_t motion_saverS2In = (int32_t)kTokens[1468].num;
inline constexpr int32_t motion_saverS2Whoosh = (int32_t)kTokens[1469].num;
inline constexpr int32_t motion_saverS3Speed = (int32_t)kTokens[1470].num;
inline constexpr int32_t motion_saverS3In = (int32_t)kTokens[1471].num;
inline constexpr int32_t motion_saverS3Whoosh = (int32_t)kTokens[1472].num;
inline constexpr int32_t motion_saverS4Speed = (int32_t)kTokens[1473].num;
inline constexpr int32_t motion_saverS4In = (int32_t)kTokens[1474].num;
inline constexpr int32_t motion_saverS4Whoosh = (int32_t)kTokens[1475].num;
inline constexpr int32_t motion_saverS5Speed = (int32_t)kTokens[1476].num;
inline constexpr int32_t motion_saverS5In = (int32_t)kTokens[1477].num;
inline constexpr int32_t motion_saverS5Whoosh = (int32_t)kTokens[1478].num;
inline constexpr int32_t motion_saverS6Speed = (int32_t)kTokens[1479].num;
inline constexpr int32_t motion_saverS6In = (int32_t)kTokens[1480].num;
inline constexpr int32_t motion_saverS6Whoosh = (int32_t)kTokens[1481].num;
inline constexpr int32_t motion_saverS7Speed = (int32_t)kTokens[1482].num;
inline constexpr int32_t motion_saverS7In = (int32_t)kTokens[1483].num;
inline constexpr int32_t motion_saverS7Whoosh = (int32_t)kTokens[1484].num;
inline constexpr int32_t motion_saverK1Speed = (int32_t)kTokens[1485].num;
inline constexpr int32_t motion_saverK1In = (int32_t)kTokens[1486].num;
inline constexpr int32_t motion_saverK1Whoosh = (int32_t)kTokens[1487].num;
inline constexpr int32_t motion_saverK2Speed = (int32_t)kTokens[1488].num;
inline constexpr int32_t motion_saverK2In = (int32_t)kTokens[1489].num;
inline constexpr int32_t motion_saverK2Whoosh = (int32_t)kTokens[1490].num;
inline constexpr int32_t saverK2Roll = (int32_t)kTokens[1491].num;
inline constexpr int32_t motion_saverK3Speed = (int32_t)kTokens[1492].num;
inline constexpr int32_t motion_saverK3In = (int32_t)kTokens[1493].num;
inline constexpr int32_t motion_saverK3Whoosh = (int32_t)kTokens[1494].num;
inline constexpr int32_t motion_saverK4Speed = (int32_t)kTokens[1495].num;
inline constexpr int32_t motion_saverK4In = (int32_t)kTokens[1496].num;
inline constexpr int32_t motion_saverK4Whoosh = (int32_t)kTokens[1497].num;
inline constexpr int32_t motion_saverK5Speed = (int32_t)kTokens[1498].num;
inline constexpr int32_t motion_saverK5In = (int32_t)kTokens[1499].num;
inline constexpr int32_t motion_saverK5Whoosh = (int32_t)kTokens[1500].num;
inline constexpr int32_t motion_saverK6Speed = (int32_t)kTokens[1501].num;
inline constexpr int32_t motion_saverK6In = (int32_t)kTokens[1502].num;
inline constexpr int32_t motion_saverK6Whoosh = (int32_t)kTokens[1503].num;
inline constexpr int32_t motion_saverP1Speed = (int32_t)kTokens[1504].num;
inline constexpr int32_t motion_saverP1In = (int32_t)kTokens[1505].num;
inline constexpr int32_t motion_saverP1Whoosh = (int32_t)kTokens[1506].num;
inline constexpr int32_t motion_saverP2Speed = (int32_t)kTokens[1507].num;
inline constexpr int32_t motion_saverP2In = (int32_t)kTokens[1508].num;
inline constexpr int32_t motion_saverP2Whoosh = (int32_t)kTokens[1509].num;
inline constexpr int32_t motion_saverP3Speed = (int32_t)kTokens[1510].num;
inline constexpr int32_t motion_saverP3In = (int32_t)kTokens[1511].num;
inline constexpr int32_t motion_saverP3Whoosh = (int32_t)kTokens[1512].num;
inline constexpr int32_t motion_saverP4Speed = (int32_t)kTokens[1513].num;
inline constexpr int32_t motion_saverP4In = (int32_t)kTokens[1514].num;
inline constexpr int32_t motion_saverP4Whoosh = (int32_t)kTokens[1515].num;
inline constexpr int32_t motion_saverP5Speed = (int32_t)kTokens[1516].num;
inline constexpr int32_t motion_saverP5In = (int32_t)kTokens[1517].num;
inline constexpr int32_t motion_saverP5Whoosh = (int32_t)kTokens[1518].num;
inline constexpr int32_t motion_saverR1Speed = (int32_t)kTokens[1519].num;
inline constexpr int32_t motion_saverR1In = (int32_t)kTokens[1520].num;
inline constexpr int32_t motion_saverR1Whoosh = (int32_t)kTokens[1521].num;
inline constexpr int32_t motion_saverR2Speed = (int32_t)kTokens[1522].num;
inline constexpr int32_t motion_saverR2In = (int32_t)kTokens[1523].num;
inline constexpr int32_t motion_saverR2Whoosh = (int32_t)kTokens[1524].num;
inline constexpr int32_t motion_saverR3Speed = (int32_t)kTokens[1525].num;
inline constexpr int32_t motion_saverR3In = (int32_t)kTokens[1526].num;
inline constexpr int32_t motion_saverR3Whoosh = (int32_t)kTokens[1527].num;
inline constexpr int32_t motion_saverR4Speed = (int32_t)kTokens[1528].num;
inline constexpr int32_t motion_saverR4In = (int32_t)kTokens[1529].num;
inline constexpr int32_t motion_saverR4Whoosh = (int32_t)kTokens[1530].num;
inline constexpr int32_t motion_saverJ1Speed = (int32_t)kTokens[1531].num;
inline constexpr int32_t motion_saverJ1In = (int32_t)kTokens[1532].num;
inline constexpr int32_t motion_saverJ1Whoosh = (int32_t)kTokens[1533].num;
inline constexpr int32_t motion_saverJ2Speed = (int32_t)kTokens[1534].num;
inline constexpr int32_t motion_saverJ2In = (int32_t)kTokens[1535].num;
inline constexpr int32_t motion_saverJ2Whoosh = (int32_t)kTokens[1536].num;
inline constexpr int32_t motion_saverJ3Speed = (int32_t)kTokens[1537].num;
inline constexpr int32_t motion_saverJ3In = (int32_t)kTokens[1538].num;
inline constexpr int32_t motion_saverJ3Whoosh = (int32_t)kTokens[1539].num;
inline constexpr int32_t motion_saverJ4Speed = (int32_t)kTokens[1540].num;
inline constexpr int32_t motion_saverJ4In = (int32_t)kTokens[1541].num;
inline constexpr int32_t motion_saverJ4Whoosh = (int32_t)kTokens[1542].num;
inline constexpr int32_t motion_saverJ5Speed = (int32_t)kTokens[1543].num;
inline constexpr int32_t motion_saverJ5In = (int32_t)kTokens[1544].num;
inline constexpr int32_t motion_saverJ5Whoosh = (int32_t)kTokens[1545].num;
inline constexpr int32_t motion_saverJ6Speed = (int32_t)kTokens[1546].num;
inline constexpr int32_t motion_saverJ6In = (int32_t)kTokens[1547].num;
inline constexpr int32_t motion_saverJ6Whoosh = (int32_t)kTokens[1548].num;
inline constexpr int32_t motion_saverL1Speed = (int32_t)kTokens[1549].num;
inline constexpr int32_t motion_saverL1In = (int32_t)kTokens[1550].num;
inline constexpr int32_t motion_saverL1Whoosh = (int32_t)kTokens[1551].num;
inline constexpr int32_t motion_saverL2Speed = (int32_t)kTokens[1552].num;
inline constexpr int32_t motion_saverL2In = (int32_t)kTokens[1553].num;
inline constexpr int32_t motion_saverL2Whoosh = (int32_t)kTokens[1554].num;
inline constexpr int32_t motion_saverL3Speed = (int32_t)kTokens[1555].num;
inline constexpr int32_t motion_saverL3In = (int32_t)kTokens[1556].num;
inline constexpr int32_t motion_saverL3Whoosh = (int32_t)kTokens[1557].num;
inline constexpr int32_t motion_saverL4Speed = (int32_t)kTokens[1558].num;
inline constexpr int32_t motion_saverL4In = (int32_t)kTokens[1559].num;
inline constexpr int32_t motion_saverL4Whoosh = (int32_t)kTokens[1560].num;
inline constexpr int32_t motion_saverL5Speed = (int32_t)kTokens[1561].num;
inline constexpr int32_t motion_saverL5In = (int32_t)kTokens[1562].num;
inline constexpr int32_t motion_saverL5Whoosh = (int32_t)kTokens[1563].num;
inline constexpr int32_t motion_saverM1Speed = (int32_t)kTokens[1564].num;
inline constexpr int32_t motion_saverM1In = (int32_t)kTokens[1565].num;
inline constexpr int32_t motion_saverM1Whoosh = (int32_t)kTokens[1566].num;
inline constexpr int32_t motion_saverM2Speed = (int32_t)kTokens[1567].num;
inline constexpr int32_t motion_saverM2In = (int32_t)kTokens[1568].num;
inline constexpr int32_t motion_saverM2Whoosh = (int32_t)kTokens[1569].num;
inline constexpr int32_t motion_saverM3Speed = (int32_t)kTokens[1570].num;
inline constexpr int32_t motion_saverM3In = (int32_t)kTokens[1571].num;
inline constexpr int32_t motion_saverM3Whoosh = (int32_t)kTokens[1572].num;
inline constexpr int32_t motion_saverM4Speed = (int32_t)kTokens[1573].num;
inline constexpr int32_t motion_saverM4In = (int32_t)kTokens[1574].num;
inline constexpr int32_t motion_saverM4Whoosh = (int32_t)kTokens[1575].num;
inline constexpr int32_t motion_saverM5Speed = (int32_t)kTokens[1576].num;
inline constexpr int32_t motion_saverM5In = (int32_t)kTokens[1577].num;
inline constexpr int32_t motion_saverM5Whoosh = (int32_t)kTokens[1578].num;
inline constexpr int32_t motion_saverM6Speed = (int32_t)kTokens[1579].num;
inline constexpr int32_t motion_saverM6In = (int32_t)kTokens[1580].num;
inline constexpr int32_t motion_saverM6Whoosh = (int32_t)kTokens[1581].num;
inline constexpr int32_t motion_saverN1Speed = (int32_t)kTokens[1582].num;
inline constexpr int32_t motion_saverN1In = (int32_t)kTokens[1583].num;
inline constexpr int32_t motion_saverN1Whoosh = (int32_t)kTokens[1584].num;
inline constexpr int32_t motion_saverN2Speed = (int32_t)kTokens[1585].num;
inline constexpr int32_t motion_saverN2In = (int32_t)kTokens[1586].num;
inline constexpr int32_t motion_saverN2Whoosh = (int32_t)kTokens[1587].num;
inline constexpr int32_t motion_saverN3Speed = (int32_t)kTokens[1588].num;
inline constexpr int32_t motion_saverN3In = (int32_t)kTokens[1589].num;
inline constexpr int32_t motion_saverN3Whoosh = (int32_t)kTokens[1590].num;
inline constexpr int32_t motion_saverN4Speed = (int32_t)kTokens[1591].num;
inline constexpr int32_t motion_saverN4In = (int32_t)kTokens[1592].num;
inline constexpr int32_t motion_saverN4Whoosh = (int32_t)kTokens[1593].num;
inline constexpr int32_t motion_saverN5Speed = (int32_t)kTokens[1594].num;
inline constexpr int32_t motion_saverN5In = (int32_t)kTokens[1595].num;
inline constexpr int32_t motion_saverN5Whoosh = (int32_t)kTokens[1596].num;
inline constexpr int32_t motion_saverN6Speed = (int32_t)kTokens[1597].num;
inline constexpr int32_t motion_saverN6In = (int32_t)kTokens[1598].num;
inline constexpr int32_t motion_saverN6Whoosh = (int32_t)kTokens[1599].num;
inline constexpr int32_t motion_saverQ1Speed = (int32_t)kTokens[1600].num;
inline constexpr int32_t motion_saverQ1In = (int32_t)kTokens[1601].num;
inline constexpr int32_t motion_saverQ1Whoosh = (int32_t)kTokens[1602].num;
inline constexpr int32_t motion_saverQ2Speed = (int32_t)kTokens[1603].num;
inline constexpr int32_t motion_saverQ2In = (int32_t)kTokens[1604].num;
inline constexpr int32_t motion_saverQ2Whoosh = (int32_t)kTokens[1605].num;
inline constexpr int32_t motion_saverQ3Speed = (int32_t)kTokens[1606].num;
inline constexpr int32_t motion_saverQ3In = (int32_t)kTokens[1607].num;
inline constexpr int32_t motion_saverQ3Whoosh = (int32_t)kTokens[1608].num;
inline constexpr int32_t motion_saverQ4Speed = (int32_t)kTokens[1609].num;
inline constexpr int32_t motion_saverQ4In = (int32_t)kTokens[1610].num;
inline constexpr int32_t motion_saverQ4Whoosh = (int32_t)kTokens[1611].num;
inline constexpr int32_t motion_saverQ5Speed = (int32_t)kTokens[1612].num;
inline constexpr int32_t motion_saverQ5In = (int32_t)kTokens[1613].num;
inline constexpr int32_t motion_saverQ5Whoosh = (int32_t)kTokens[1614].num;
inline constexpr int32_t motion_saverQ6Speed = (int32_t)kTokens[1615].num;
inline constexpr int32_t motion_saverQ6In = (int32_t)kTokens[1616].num;
inline constexpr int32_t motion_saverQ6Whoosh = (int32_t)kTokens[1617].num;
inline constexpr int32_t motion_saverQ7Speed = (int32_t)kTokens[1618].num;
inline constexpr int32_t motion_saverQ7In = (int32_t)kTokens[1619].num;
inline constexpr int32_t motion_saverQ7Whoosh = (int32_t)kTokens[1620].num;
inline constexpr int32_t motion_saverALength = (int32_t)kTokens[1621].num;
inline constexpr int32_t motion_saverBLength = (int32_t)kTokens[1622].num;
inline constexpr int32_t motion_saverDLength = (int32_t)kTokens[1623].num;
inline constexpr int32_t motion_saverELength = (int32_t)kTokens[1624].num;
inline constexpr int32_t motion_saverFLength = (int32_t)kTokens[1625].num;
inline constexpr int32_t motion_saverHLength = (int32_t)kTokens[1626].num;
inline constexpr int32_t motion_saverSLength = (int32_t)kTokens[1627].num;
inline constexpr int32_t motion_saverKLength = (int32_t)kTokens[1628].num;
inline constexpr int32_t motion_saverPLength = (int32_t)kTokens[1629].num;
inline constexpr int32_t motion_saverRLength = (int32_t)kTokens[1630].num;
inline constexpr int32_t motion_saverJLength = (int32_t)kTokens[1631].num;
inline constexpr int32_t motion_saverLLength = (int32_t)kTokens[1632].num;
inline constexpr int32_t motion_saverMLength = (int32_t)kTokens[1633].num;
inline constexpr int32_t motion_saverNLength = (int32_t)kTokens[1634].num;
inline constexpr int32_t motion_saverQLength = (int32_t)kTokens[1635].num;
inline constexpr int32_t motion_saverPairBudget = (int32_t)kTokens[1636].num;
inline constexpr int32_t motion_saverPass = (int32_t)kTokens[1637].num;
inline constexpr int32_t motion_saverTileTouch = (int32_t)kTokens[1638].num;
inline constexpr int32_t motion_saverOpenHold = (int32_t)kTokens[1639].num;
inline constexpr int32_t saverD1Join = (int32_t)kTokens[1640].num;
inline constexpr int32_t saverB4Period = (int32_t)kTokens[1641].num;
inline constexpr int32_t saverS4Period = (int32_t)kTokens[1642].num;
inline constexpr int32_t saverE2Period = (int32_t)kTokens[1643].num;
inline constexpr int32_t saverF1Gap = (int32_t)kTokens[1644].num;
inline constexpr int32_t saverF2Gap = (int32_t)kTokens[1645].num;
inline constexpr int32_t saverK2Split = (int32_t)kTokens[1646].num;
inline constexpr int32_t saverK2Gap = (int32_t)kTokens[1647].num;
inline constexpr int32_t saverP2Split = (int32_t)kTokens[1648].num;
inline constexpr int32_t saverP2Gap = (int32_t)kTokens[1649].num;
inline constexpr int32_t saverH6Split = (int32_t)kTokens[1650].num;
inline constexpr int32_t saverH6Gap = (int32_t)kTokens[1651].num;
inline constexpr int32_t saverB3Split = (int32_t)kTokens[1652].num;
inline constexpr int32_t saverB3Gap = (int32_t)kTokens[1653].num;
inline constexpr int32_t saverD3Split = (int32_t)kTokens[1654].num;
inline constexpr int32_t saverD3Gap = (int32_t)kTokens[1655].num;
inline constexpr int32_t saverF5Split = (int32_t)kTokens[1656].num;
inline constexpr int32_t saverF5Gap = (int32_t)kTokens[1657].num;
inline constexpr int32_t saverE3Gap = (int32_t)kTokens[1658].num;
inline constexpr int32_t saverA3Split = (int32_t)kTokens[1659].num;
inline constexpr int32_t saverA3Gap = (int32_t)kTokens[1660].num;
inline constexpr int32_t saverA2Gap = (int32_t)kTokens[1661].num;
inline constexpr int32_t saverCrossGap = (int32_t)kTokens[1662].num;
inline constexpr int32_t saverSlotGap = (int32_t)kTokens[1663].num;
inline constexpr int32_t saverFitReach = (int32_t)kTokens[1664].num;
inline constexpr int32_t saverTouch = (int32_t)kTokens[1665].num;
inline constexpr int32_t saverTileTouch = (int32_t)kTokens[1666].num;
inline constexpr int32_t saverPackGap = (int32_t)kTokens[1667].num;
inline constexpr int32_t saverF1Trail = (int32_t)kTokens[1668].num;
inline constexpr int32_t saverF2Trail = (int32_t)kTokens[1669].num;
inline constexpr int32_t motion_saverWhoosh = (int32_t)kTokens[1670].num;
inline constexpr int32_t motion_saverGapMin = (int32_t)kTokens[1671].num;
inline constexpr int32_t motion_saverGapMax = (int32_t)kTokens[1672].num;
inline constexpr int32_t motion_saverGapMode = (int32_t)kTokens[1673].num;
inline constexpr int32_t motion_saverE1Entry = (int32_t)kTokens[1674].num;
inline constexpr int32_t saverE1Shift = (int32_t)kTokens[1675].num;
inline constexpr int32_t motion_saverE1Fade = (int32_t)kTokens[1676].num;
inline constexpr int32_t motion_saverA1Entry = (int32_t)kTokens[1677].num;
inline constexpr int32_t saverA1Shift = (int32_t)kTokens[1678].num;
inline constexpr int32_t motion_saverF1Entry = (int32_t)kTokens[1679].num;
inline constexpr int32_t saverF1Shift = (int32_t)kTokens[1680].num;
inline constexpr int32_t motion_saverF2Entry = (int32_t)kTokens[1681].num;
inline constexpr int32_t saverF2Shift = (int32_t)kTokens[1682].num;
inline constexpr int32_t motion_saverK1Entry = (int32_t)kTokens[1683].num;
inline constexpr int32_t saverK1Shift = (int32_t)kTokens[1684].num;
inline constexpr int32_t motion_saverK1Fade = (int32_t)kTokens[1685].num;
inline constexpr int32_t motion_saverP1Entry = (int32_t)kTokens[1686].num;
inline constexpr int32_t saverP1Shift = (int32_t)kTokens[1687].num;
inline constexpr int32_t motion_saverP1Fade = (int32_t)kTokens[1688].num;
inline constexpr int32_t motion_saverR1Entry = (int32_t)kTokens[1689].num;
inline constexpr int32_t saverR1Shift = (int32_t)kTokens[1690].num;
inline constexpr int32_t motion_saverH1Entry = (int32_t)kTokens[1691].num;
inline constexpr int32_t saverH1Shift = (int32_t)kTokens[1692].num;
inline constexpr int32_t saverH1Roll = (int32_t)kTokens[1693].num;
inline constexpr int32_t motion_saverH1Fade = (int32_t)kTokens[1694].num;
inline constexpr int32_t motion_saverFFade = (int32_t)kTokens[1695].num;
inline constexpr int32_t motion_saverNpHold = (int32_t)kTokens[1696].num;
inline constexpr int32_t motion_saverNpBlackMin = (int32_t)kTokens[1697].num;
inline constexpr int32_t motion_saverNpBlackMax = (int32_t)kTokens[1698].num;
inline constexpr int32_t motion_saverFade = (int32_t)kTokens[1699].num;
inline constexpr int32_t motion_saverFadeRings = (int32_t)kTokens[1700].num;
inline constexpr int32_t motion_saverZoom = (int32_t)kTokens[1701].num;
inline constexpr const char* motion_saverFadeForm = kTokens[1702].value;
inline constexpr int32_t motion_saverKeyWindow = (int32_t)kTokens[1703].num;
inline constexpr const char* motion_npWakeZoom = kTokens[1704].value;
inline constexpr int32_t motion_npWake = (int32_t)kTokens[1705].num;
inline constexpr int32_t motion_npWakeScale = (int32_t)kTokens[1706].num;
inline constexpr int32_t motion_npWakeTitleScale = (int32_t)kTokens[1707].num;
inline constexpr int32_t motion_npWakeContentDelay = (int32_t)kTokens[1708].num;
inline constexpr int32_t motion_npWakeLinesDelay = (int32_t)kTokens[1709].num;
inline constexpr int32_t motion_npWakeContent = (int32_t)kTokens[1710].num;
inline constexpr int32_t motion_npWakeNextDelay = (int32_t)kTokens[1711].num;
inline constexpr int32_t motion_npWakeNext = (int32_t)kTokens[1712].num;
inline constexpr int32_t motion_npWakeBackDelay = (int32_t)kTokens[1713].num;
inline constexpr int32_t motion_npWakeBack = (int32_t)kTokens[1714].num;
inline constexpr int32_t motion_npWakeRingsDelay = (int32_t)kTokens[1715].num;
inline constexpr int32_t motion_npWakeRings = (int32_t)kTokens[1716].num;
inline constexpr int32_t motion_npWakeLight = (int32_t)kTokens[1717].num;
inline constexpr int32_t npWakeTitleX = (int32_t)kTokens[1718].num;
inline constexpr int32_t npWakeTitleDrop = (int32_t)kTokens[1719].num;
inline constexpr int32_t motion_npZoomLead = (int32_t)kTokens[1720].num;
inline constexpr int32_t npWakePageDrop = (int32_t)kTokens[1721].num;
inline constexpr int32_t npWakeBackX = (int32_t)kTokens[1722].num;
inline constexpr int32_t npWakeBackY = (int32_t)kTokens[1723].num;
inline constexpr int32_t npT16PageDrop = (int32_t)kTokens[1724].num;
inline constexpr int32_t npT16BackX = (int32_t)kTokens[1725].num;
inline constexpr int32_t npT16BackY = (int32_t)kTokens[1726].num;
inline constexpr int32_t motion_npT16PageZoom = (int32_t)kTokens[1727].num;
inline constexpr int32_t motion_npT16PageLead = (int32_t)kTokens[1728].num;
inline constexpr int32_t saver_aheadMs = (int32_t)kTokens[1729].num;
inline constexpr int32_t saverA1Across = (int32_t)kTokens[1730].num;
inline constexpr int32_t saverA2Across = (int32_t)kTokens[1731].num;
inline constexpr int32_t saverA3Across = (int32_t)kTokens[1732].num;
inline constexpr int32_t saverA4Across = (int32_t)kTokens[1733].num;
inline constexpr int32_t saverA5Across = (int32_t)kTokens[1734].num;
inline constexpr int32_t saverA6Across = (int32_t)kTokens[1735].num;
inline constexpr int32_t saverA7Across = (int32_t)kTokens[1736].num;
inline constexpr int32_t saverA8Across = (int32_t)kTokens[1737].num;
inline constexpr int32_t saverB1Across = (int32_t)kTokens[1738].num;
inline constexpr int32_t saverB2Across = (int32_t)kTokens[1739].num;
inline constexpr int32_t saverB3Across = (int32_t)kTokens[1740].num;
inline constexpr int32_t saverB4Across = (int32_t)kTokens[1741].num;
inline constexpr int32_t saverB5Across = (int32_t)kTokens[1742].num;
inline constexpr int32_t saverB6Across = (int32_t)kTokens[1743].num;
inline constexpr int32_t saverB7Across = (int32_t)kTokens[1744].num;
inline constexpr int32_t saverD1Across = (int32_t)kTokens[1745].num;
inline constexpr int32_t saverD2Across = (int32_t)kTokens[1746].num;
inline constexpr int32_t saverD3Across = (int32_t)kTokens[1747].num;
inline constexpr int32_t saverD4Across = (int32_t)kTokens[1748].num;
inline constexpr int32_t saverD5Across = (int32_t)kTokens[1749].num;
inline constexpr int32_t saverD6Across = (int32_t)kTokens[1750].num;
inline constexpr int32_t saverE1Across = (int32_t)kTokens[1751].num;
inline constexpr int32_t saverE2Across = (int32_t)kTokens[1752].num;
inline constexpr int32_t saverE3Across = (int32_t)kTokens[1753].num;
inline constexpr int32_t saverE5Across = (int32_t)kTokens[1754].num;
inline constexpr int32_t saverF1Across = (int32_t)kTokens[1755].num;
inline constexpr int32_t saverF2Across = (int32_t)kTokens[1756].num;
inline constexpr int32_t saverF3Across = (int32_t)kTokens[1757].num;
inline constexpr int32_t saverF4Across = (int32_t)kTokens[1758].num;
inline constexpr int32_t saverF5Across = (int32_t)kTokens[1759].num;
inline constexpr int32_t saverH1Across = (int32_t)kTokens[1760].num;
inline constexpr int32_t saverH3Across = (int32_t)kTokens[1761].num;
inline constexpr int32_t saverH4Across = (int32_t)kTokens[1762].num;
inline constexpr int32_t saverH5Across = (int32_t)kTokens[1763].num;
inline constexpr int32_t saverH6Across = (int32_t)kTokens[1764].num;
inline constexpr int32_t saverH7Across = (int32_t)kTokens[1765].num;
inline constexpr int32_t saverH8Across = (int32_t)kTokens[1766].num;
inline constexpr int32_t saverS1Across = (int32_t)kTokens[1767].num;
inline constexpr int32_t saverS2Across = (int32_t)kTokens[1768].num;
inline constexpr int32_t saverS3Across = (int32_t)kTokens[1769].num;
inline constexpr int32_t saverS4Across = (int32_t)kTokens[1770].num;
inline constexpr int32_t saverS5Across = (int32_t)kTokens[1771].num;
inline constexpr int32_t saverS6Across = (int32_t)kTokens[1772].num;
inline constexpr int32_t saverS7Across = (int32_t)kTokens[1773].num;
inline constexpr int32_t saverK1Across = (int32_t)kTokens[1774].num;
inline constexpr int32_t saverK2Across = (int32_t)kTokens[1775].num;
inline constexpr int32_t saverK3Across = (int32_t)kTokens[1776].num;
inline constexpr int32_t saverK4Across = (int32_t)kTokens[1777].num;
inline constexpr int32_t saverK5Across = (int32_t)kTokens[1778].num;
inline constexpr int32_t saverK6Across = (int32_t)kTokens[1779].num;
inline constexpr int32_t saverP1Across = (int32_t)kTokens[1780].num;
inline constexpr int32_t saverP2Across = (int32_t)kTokens[1781].num;
inline constexpr int32_t saverP3Across = (int32_t)kTokens[1782].num;
inline constexpr int32_t saverP4Across = (int32_t)kTokens[1783].num;
inline constexpr int32_t saverP5Across = (int32_t)kTokens[1784].num;
inline constexpr int32_t saverR1Across = (int32_t)kTokens[1785].num;
inline constexpr int32_t saverR2Across = (int32_t)kTokens[1786].num;
inline constexpr int32_t saverR3Across = (int32_t)kTokens[1787].num;
inline constexpr int32_t saverR4Across = (int32_t)kTokens[1788].num;
inline constexpr int32_t saverJ1Across = (int32_t)kTokens[1789].num;
inline constexpr int32_t saverJ2Across = (int32_t)kTokens[1790].num;
inline constexpr int32_t saverJ3Across = (int32_t)kTokens[1791].num;
inline constexpr int32_t saverJ4Across = (int32_t)kTokens[1792].num;
inline constexpr int32_t saverJ5Across = (int32_t)kTokens[1793].num;
inline constexpr int32_t saverJ6Across = (int32_t)kTokens[1794].num;
inline constexpr int32_t saverL1Across = (int32_t)kTokens[1795].num;
inline constexpr int32_t saverL2Across = (int32_t)kTokens[1796].num;
inline constexpr int32_t saverL3Across = (int32_t)kTokens[1797].num;
inline constexpr int32_t saverL4Across = (int32_t)kTokens[1798].num;
inline constexpr int32_t saverL5Across = (int32_t)kTokens[1799].num;
inline constexpr int32_t saverM1Across = (int32_t)kTokens[1800].num;
inline constexpr int32_t saverM2Across = (int32_t)kTokens[1801].num;
inline constexpr int32_t saverM3Across = (int32_t)kTokens[1802].num;
inline constexpr int32_t saverM4Across = (int32_t)kTokens[1803].num;
inline constexpr int32_t saverM5Across = (int32_t)kTokens[1804].num;
inline constexpr int32_t saverM6Across = (int32_t)kTokens[1805].num;
inline constexpr int32_t saverN1Across = (int32_t)kTokens[1806].num;
inline constexpr int32_t saverN2Across = (int32_t)kTokens[1807].num;
inline constexpr int32_t saverN3Across = (int32_t)kTokens[1808].num;
inline constexpr int32_t saverN4Across = (int32_t)kTokens[1809].num;
inline constexpr int32_t saverN5Across = (int32_t)kTokens[1810].num;
inline constexpr int32_t saverN6Across = (int32_t)kTokens[1811].num;
inline constexpr int32_t saverQ1Across = (int32_t)kTokens[1812].num;
inline constexpr int32_t saverQ2Across = (int32_t)kTokens[1813].num;
inline constexpr int32_t saverQ3Across = (int32_t)kTokens[1814].num;
inline constexpr int32_t saverQ4Across = (int32_t)kTokens[1815].num;
inline constexpr int32_t saverQ5Across = (int32_t)kTokens[1816].num;
inline constexpr int32_t saverQ6Across = (int32_t)kTokens[1817].num;
inline constexpr int32_t saverQ7Across = (int32_t)kTokens[1818].num;
inline constexpr int32_t motion_backdropFade = (int32_t)kTokens[1819].num;
inline constexpr int32_t motion_lockCommit = (int32_t)kTokens[1820].num;
inline constexpr int32_t motion_lockSliverDelay = (int32_t)kTokens[1821].num;
inline constexpr int32_t motion_lockSliver = (int32_t)kTokens[1822].num;
inline constexpr int32_t motion_lockSliverAlpha = (int32_t)kTokens[1823].num;
inline constexpr int32_t motion_decel_x1 = (int32_t)kTokens[1824].num;
inline constexpr int32_t motion_decel_y1 = (int32_t)kTokens[1825].num;
inline constexpr int32_t motion_decel_x2 = (int32_t)kTokens[1826].num;
inline constexpr int32_t motion_decel_y2 = (int32_t)kTokens[1827].num;
inline constexpr int32_t motion_strip_x1 = (int32_t)kTokens[1828].num;
inline constexpr int32_t motion_strip_y1 = (int32_t)kTokens[1829].num;
inline constexpr int32_t motion_strip_x2 = (int32_t)kTokens[1830].num;
inline constexpr int32_t motion_strip_y2 = (int32_t)kTokens[1831].num;
inline constexpr int32_t input_keyHoldMs = (int32_t)kTokens[1832].num;
inline constexpr int32_t input_volumeHoldMs = (int32_t)kTokens[1833].num;
inline constexpr int32_t input_volumeRepeatMs = (int32_t)kTokens[1834].num;
inline constexpr int32_t input_padHoldMs = (int32_t)kTokens[1835].num;
inline constexpr int32_t input_padRepeatMs = (int32_t)kTokens[1836].num;
inline constexpr int32_t input_remoteDoubleMs = (int32_t)kTokens[1837].num;
inline constexpr int32_t input_remoteHoldMs = (int32_t)kTokens[1838].num;
inline constexpr int32_t input_knobDoubleMs = (int32_t)kTokens[1839].num;
inline constexpr int32_t input_knobHoldMs = (int32_t)kTokens[1840].num;
inline constexpr int32_t input_knobHoldLongMs = (int32_t)kTokens[1841].num;
inline constexpr int32_t input_modeExitHoldMs = (int32_t)kTokens[1842].num;
inline constexpr int32_t input_searchDebounceMs = (int32_t)kTokens[1843].num;
inline constexpr int32_t input_saverWakeEatMs = (int32_t)kTokens[1844].num;
inline constexpr int32_t power_screenOffDefaultS = (int32_t)kTokens[1845].num;
inline constexpr int32_t history_rows = (int32_t)kTokens[1846].num;
inline constexpr int32_t history_tableCap = (int32_t)kTokens[1847].num;
inline constexpr int32_t quickplay_tiles = (int32_t)kTokens[1848].num;
inline constexpr int32_t bt_pairingS = (int32_t)kTokens[1849].num;
inline constexpr int32_t bt_discoverS = (int32_t)kTokens[1850].num;
inline constexpr int32_t btNameDrop = (int32_t)kTokens[1851].num;
inline constexpr int32_t btStateDrop = (int32_t)kTokens[1852].num;
inline constexpr int32_t btRowDrop = (int32_t)kTokens[1853].num;
inline constexpr int32_t btRingDrop = (int32_t)kTokens[1854].num;
inline constexpr int32_t eq_preampMin = (int32_t)kTokens[1855].num;
inline constexpr int32_t eq_preampMax = (int32_t)kTokens[1856].num;
inline constexpr int32_t eq_gainMin = (int32_t)kTokens[1857].num;
inline constexpr int32_t eq_gainMax = (int32_t)kTokens[1858].num;
inline constexpr int32_t eq_qMin = (int32_t)kTokens[1859].num;
inline constexpr int32_t eq_qMax = (int32_t)kTokens[1860].num;
inline constexpr int32_t eq_freqMin = (int32_t)kTokens[1861].num;
inline constexpr int32_t eq_freqMax = (int32_t)kTokens[1862].num;
inline constexpr int32_t eq_freqPoints = (int32_t)kTokens[1863].num;
inline constexpr int32_t eq_bands = (int32_t)kTokens[1864].num;
inline constexpr int32_t eq_profilesMax = (int32_t)kTokens[1865].num;
inline constexpr int32_t eq_importsMax = (int32_t)kTokens[1866].num;
inline constexpr int32_t settings_backupsMax = (int32_t)kTokens[1867].num;
inline constexpr int32_t settings_backupMaxKib = (int32_t)kTokens[1868].num;
inline constexpr int32_t eq_fileMaxKib = (int32_t)kTokens[1869].num;
inline constexpr int32_t eq_importMs = (int32_t)kTokens[1870].num;
inline constexpr int32_t volume_stepDefault = (int32_t)kTokens[1871].num;
inline constexpr const char* settings_volumeSteps = kTokens[1872].value;
inline constexpr const char* settings_saverSteps = kTokens[1873].value;
inline constexpr const char* settings_screenOffSteps = kTokens[1874].value;
inline constexpr const char* settings_sleepSteps = kTokens[1875].value;
inline constexpr const char* settings_idleSteps = kTokens[1876].value;
inline constexpr int32_t settings_saverStart = (int32_t)kTokens[1877].num;
inline constexpr int32_t settings_npReturn = (int32_t)kTokens[1878].num;
inline constexpr int32_t settings_screenOffDefault = (int32_t)kTokens[1879].num;
inline constexpr int32_t settings_idleDefault = (int32_t)kTokens[1880].num;
inline constexpr int32_t settings_writeDelay = (int32_t)kTokens[1881].num;
inline constexpr int32_t settings_yearMin = (int32_t)kTokens[1882].num;
inline constexpr int32_t settings_yearMax = (int32_t)kTokens[1883].num;
inline constexpr int32_t settings_clockYearMin = (int32_t)kTokens[1884].num;
inline constexpr int32_t update_batteryMin = (int32_t)kTokens[1885].num;
inline constexpr int32_t volume_percentDbDivisor = (int32_t)kTokens[1886].num;
inline constexpr int32_t settings_filterCount = (int32_t)kTokens[1887].num;
inline constexpr int32_t settings_balanceMax = (int32_t)kTokens[1888].num;
inline constexpr int32_t settings_balanceStep = (int32_t)kTokens[1889].num;
inline constexpr const char* settings_maxVolumeSteps = kTokens[1890].value;
inline constexpr int32_t settings_maxVolumeDefault = (int32_t)kTokens[1891].num;
inline constexpr const char* settings_powerOnSteps = kTokens[1892].value;
inline constexpr const char* settings_crossfadeSteps = kTokens[1893].value;
inline constexpr int32_t settings_crossfadeDefault = (int32_t)kTokens[1894].num;
inline constexpr const char* settings_brightnessSteps = kTokens[1895].value;
inline constexpr int32_t settings_brightnessDefault = (int32_t)kTokens[1896].num;
inline constexpr int32_t homeRingX = (int32_t)kTokens[1897].num;
inline constexpr int32_t homeRingY = (int32_t)kTokens[1898].num;
inline constexpr int32_t homeRingSize = (int32_t)kTokens[1899].num;
inline constexpr int32_t homeRingStroke = (int32_t)kTokens[1900].num;
inline constexpr int32_t homeRingHitBottom = (int32_t)kTokens[1901].num;
inline constexpr int32_t homeRingHalo = (int32_t)kTokens[1902].num;
inline constexpr int32_t homeRingHaloSpread = (int32_t)kTokens[1903].num;
inline constexpr int32_t homeRingHaloAlpha = (int32_t)kTokens[1904].num;
inline constexpr int32_t npSeekBandX0 = (int32_t)kTokens[1905].num;
inline constexpr int32_t npSeekBandX1 = (int32_t)kTokens[1906].num;
inline constexpr int32_t npSeekBandBottom = (int32_t)kTokens[1907].num;
inline constexpr int32_t npMarkHit = (int32_t)kTokens[1908].num;
inline constexpr int32_t npLyricPitch = (int32_t)kTokens[1909].num;
inline constexpr int32_t npLyricBottom = (int32_t)kTokens[1910].num;
inline constexpr int32_t lockLyricBaseline = (int32_t)kTokens[1911].num;
inline constexpr int32_t wifi_levelHigh = (int32_t)kTokens[1912].num;
inline constexpr int32_t wifi_levelMid = (int32_t)kTokens[1913].num;
inline constexpr int32_t gesture_swipe = (int32_t)kTokens[1914].num;
inline constexpr int32_t gesture_edge = (int32_t)kTokens[1915].num;
inline constexpr int32_t gesture_edgeRight = (int32_t)kTokens[1916].num;
inline constexpr int32_t gesture_bottom = (int32_t)kTokens[1917].num;
inline constexpr int32_t homeWatermarkGap = (int32_t)kTokens[1918].num;
inline constexpr int32_t navH = (int32_t)kTokens[1919].num;
inline constexpr int32_t navGlyph = (int32_t)kTokens[1920].num;
inline constexpr int32_t adjustExit = (int32_t)kTokens[1921].num;
inline constexpr int32_t adjustColumn = (int32_t)kTokens[1922].num;
inline constexpr int32_t adjustNumberDrop = (int32_t)kTokens[1923].num;
inline constexpr int32_t backdrop_coverSigma = (int32_t)kTokens[1924].num;
inline constexpr int32_t backdrop_coverGrid = (int32_t)kTokens[1925].num;
inline constexpr int32_t npTimePairGap = (int32_t)kTokens[1926].num;
inline constexpr int32_t homeMenuXLand = (int32_t)kTokens[1927].num;
inline constexpr int32_t homePitchLand = (int32_t)kTokens[1928].num;
inline constexpr int32_t homeFirstBaselineLand = (int32_t)kTokens[1929].num;
inline constexpr int32_t qpEdgeLand = (int32_t)kTokens[1930].num;
inline constexpr int32_t qpTileLand = (int32_t)kTokens[1931].num;
inline constexpr int32_t qpWLand = (int32_t)kTokens[1932].num;
inline constexpr int32_t gridXLand = (int32_t)kTokens[1933].num;
inline constexpr int32_t gridTileLand = (int32_t)kTokens[1934].num;
inline constexpr int32_t gridGapLand = (int32_t)kTokens[1935].num;
inline constexpr int32_t gridColsLand = (int32_t)kTokens[1936].num;
inline constexpr int32_t tileCellHLand = (int32_t)kTokens[1937].num;
inline constexpr int32_t jumpColsLand = (int32_t)kTokens[1938].num;
inline constexpr int32_t jumpGapLand = (int32_t)kTokens[1939].num;
inline constexpr int32_t jumpLeftLand = (int32_t)kTokens[1940].num;
inline constexpr int32_t jumpPitchLand = (int32_t)kTokens[1941].num;
inline constexpr int32_t jumpTopLand = (int32_t)kTokens[1942].num;
inline constexpr int32_t detailNameWLand = (int32_t)kTokens[1943].num;
inline constexpr int32_t detailRingTopLand = (int32_t)kTokens[1944].num;
inline constexpr int32_t detailListXLand = (int32_t)kTokens[1945].num;
inline constexpr int32_t detailLabelXLand = (int32_t)kTokens[1946].num;
inline constexpr int32_t detailLabelBaselineLand = (int32_t)kTokens[1947].num;
inline constexpr int32_t detailRowsTopLand = (int32_t)kTokens[1948].num;
inline constexpr int32_t albumArtTopLand = (int32_t)kTokens[1949].num;
inline constexpr int32_t albumTextXLand = (int32_t)kTokens[1950].num;
inline constexpr int32_t albumArtistBaselineLand = (int32_t)kTokens[1951].num;
inline constexpr int32_t albumTitleBaselineLand = (int32_t)kTokens[1952].num;
inline constexpr int32_t albumRowsXLand = (int32_t)kTokens[1953].num;
inline constexpr int32_t albumRowsTopLand = (int32_t)kTokens[1954].num;
inline constexpr int32_t npArtLand = (int32_t)kTokens[1955].num;
inline constexpr int32_t npArtXLand = (int32_t)kTokens[1956].num;
inline constexpr int32_t npArtTopLand = (int32_t)kTokens[1957].num;
inline constexpr int32_t npProgressYLand = (int32_t)kTokens[1958].num;
inline constexpr int32_t npTimeBaselineLand = (int32_t)kTokens[1959].num;
inline constexpr int32_t npTextXLand = (int32_t)kTokens[1960].num;
inline constexpr int32_t npArtistYLand = (int32_t)kTokens[1961].num;
inline constexpr int32_t npAlbumYLand = (int32_t)kTokens[1962].num;
inline constexpr int32_t npTitleYLand = (int32_t)kTokens[1963].num;
inline constexpr int32_t npNextBaselineLand = (int32_t)kTokens[1964].num;
inline constexpr int32_t npNextIndentLand = (int32_t)kTokens[1965].num;
inline constexpr int32_t npNextLinePitchLand = (int32_t)kTokens[1966].num;
inline constexpr int32_t npNextCountLand = (int32_t)kTokens[1967].num;
inline constexpr int32_t npRingYLand = (int32_t)kTokens[1968].num;
inline constexpr int32_t npRingCx0Land = (int32_t)kTokens[1969].num;
inline constexpr int32_t npRingCx1Land = (int32_t)kTokens[1970].num;
inline constexpr int32_t npRingCx2Land = (int32_t)kTokens[1971].num;
inline constexpr int32_t npLyricTopLand = (int32_t)kTokens[1972].num;
inline constexpr int32_t npLyricBottomLand = (int32_t)kTokens[1973].num;
inline constexpr int32_t vol_ringYLand = (int32_t)kTokens[1974].num;
inline constexpr int32_t vol_minusYLand = (int32_t)kTokens[1975].num;
inline constexpr int32_t homeWatermarkBaselineLand = (int32_t)kTokens[1976].num;
inline constexpr int32_t npFromBaselineLand = (int32_t)kTokens[1977].num;
inline constexpr int32_t npSeekBandX0Land = (int32_t)kTokens[1978].num;
inline constexpr int32_t npSeekBandX1Land = (int32_t)kTokens[1979].num;
inline constexpr int32_t npSeekBandBottomLand = (int32_t)kTokens[1980].num;

}
#endif
