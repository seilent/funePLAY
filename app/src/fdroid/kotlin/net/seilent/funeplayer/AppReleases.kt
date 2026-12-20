package net.seilent.funeplayer

import net.seilent.funekit.artist.Http
import net.seilent.funekit.artist.HttpRun
import net.seilent.funekit.artist.HttpTooBig
import net.seilent.funekit.artist.J
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Locale
import java.util.TimeZone

class Asset(val name: String, val size: Long, val url: String, val digest: String?, val sha256Url: String?)

class Release(val tag: String, val asset: Asset)

class ReleaseRefused(message: String, val step: String? = null) : IOException(message)

class ReleaseOffline(cause: IOException) : IOException(cause)

object Releases {
    private val VERSION = Regex("^v?([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
    private val HEX64 = Regex("\\b[0-9a-fA-F]{64}\\b")

    private fun digest(a: J) = a["digest"].str?.takeIf { it.startsWith("sha256:") }?.removePrefix("sha256:")?.lowercase()

    private fun https(a: J?) = a?.get("browser_download_url")?.str?.takeIf { it.startsWith("https://") }

    fun asset(tag: String) = "funeplayer-${tag.removePrefix("v")}.apk"

    private fun release(r: J): Release? {
        if (r["draft"].bool == true) return null
        val tag = r["tag_name"].str?.takeIf { it.startsWith("v") && version(it) != null } ?: return null
        val n = asset(tag)
        val assets = r["assets"].list
        val a = assets.firstOrNull { it["name"].str == n } ?: return null
        val url = https(a) ?: return null
        val size = a["size"].long ?: return null
        val sha = https(assets.firstOrNull { it["name"].str == "$n.sha256" })
        return Release(tag, Asset(n, size, url, digest(a), sha))
    }

    fun app(json: J): Release? = json.list.mapNotNull(::release).reduceOrNull { a, b -> if (newer(b.tag, a.tag) == true) b else a }

    fun version(v: String?): List<Int>? {
        val m = VERSION.find(v ?: return null) ?: return null
        return (1..3).map { m.groupValues[it].toIntOrNull() ?: return null }
    }

    fun order(tag: String, installed: String?): Int? {
        val t = version(tag) ?: return null
        val d = version(installed) ?: return null
        for (i in t.indices) if (t[i] != d[i]) return t[i].compareTo(d[i])
        return 0
    }

    fun newer(tag: String, installed: String?): Boolean? = order(tag, installed)?.let { it > 0 }

    fun sha256Line(text: String): String? = HEX64.find(text)?.value?.lowercase()
}

class AppReleases(
    private val dir: File,
    private val http: Http,
    version: String,
) {
    sealed interface Check {
        data class Found(val release: Release, val order: Int?) : Check {
            val newer get() = order?.let { it > 0 }
        }
        data object NoAsset : Check
        data object NoPublic : Check
        data class RateLimited(val until: Long) : Check
    }

    private val ua = "funeplayer/$version (https://github.com/seilent/funePLAY)"

    private inline fun releases(refused: (Check) -> Nothing): J {
        val body = File(dir, RELEASES)
        val etag = File(dir, ETAG)
        val headers = HashMap(mapOf("User-Agent" to ua, "Accept" to "application/vnd.github+json"))
        if (body.isFile && etag.isFile) headers["If-None-Match"] = etag.readText().trim()
        val r = try {
            http.get(URL, headers, null)
        } catch (e: HttpTooBig) {
            throw ReleaseRefused(CHECK_FAILED, "list size")
        } catch (e: IOException) {
            throw ReleaseOffline(e)
        }
        if (r.body.size > MAX_LIST) throw ReleaseRefused(CHECK_FAILED, "list size")
        val text = when {
            r.code == 200 -> r.text.also {
                save(body, r.body)
                r.headers["etag"]?.let { e -> save(etag, e.toByteArray()) } ?: etag.delete()
            }
            r.code == 304 && body.isFile -> body.readText()
            r.code == 404 -> refused(Check.NoPublic)
            r.code == 403 || r.code == 429 -> refused(Check.RateLimited(reset(r.headers)))
            r.code in 500..599 -> throw ReleaseRefused(LATER, "http ${r.code}")
            else -> throw IOException("http ${r.code}: $URL")
        }
        return try {
            J.parse(text)
        } catch (e: IllegalArgumentException) {
            throw ReleaseRefused(CHECK_FAILED, "json ${e.message}")
        }
    }

    private fun reset(h: Map<String, String>): Long {
        val now = System.currentTimeMillis()
        val wait = h["retry-after"]?.trim()?.toLongOrNull() ?: h["x-ratelimit-reset"]?.trim()?.toLongOrNull()?.let { at ->
            val server = h["date"]?.let { d -> runCatching { httpDate().parse(d)?.time?.div(1000) }.getOrNull() }
            at - (server ?: (now / 1000))
        } ?: return now + HOUR_MS
        return now + wait.coerceIn(0, HOUR_MS / 1000) * 1000
    }

    @Synchronized
    fun app(installed: String?): Check {
        val json = releases { return it }
        val rel = Releases.app(json) ?: return Check.NoAsset
        return Check.Found(rel, Releases.order(rel.tag, installed))
    }

    fun file(rel: Release) = File(dir, "${rel.tag}/${rel.asset.name}")

    fun sha256(a: Asset, run: HttpRun?): String {
        val listed = a.sha256Url?.let { u ->
            val r = http.get(u, mapOf("User-Agent" to ua), run)
            if (r.code != 200) throw IOException("http ${r.code}: $u")
            Releases.sha256Line(r.text) ?: throw ReleaseRefused(DAMAGED)
        }
        if (listed != null && a.digest != null && listed != a.digest) throw ReleaseRefused(DAMAGED)
        return listed ?: a.digest ?: throw ReleaseRefused(UNVERIFIED)
    }

    fun download(rel: Release, run: HttpRun?, progress: (Long, Long) -> Unit = { _, _ -> }): File {
        val a = rel.asset
        val size = a.size
        if (size > MAX_APK) throw IOException("listed size $size over $MAX_APK: ${a.url}")
        val f = file(rel)
        if (f.isFile && f.length() == size) return f
        val want = sha256(a, run)
        f.parentFile?.mkdirs()
        val part = File(f.path + PART)
        if (part.length() > size) part.delete()
        val from = part.length()
        var over = false
        if (from < size) {
            val headers = HashMap(mapOf("User-Agent" to ua))
            if (from > 0) headers["Range"] = "bytes=$from-"
            var out: FileOutputStream? = null
            var have = from
            try {
                val r = http.download(a.url, headers, run) { code, buf, n ->
                    val o = out ?: FileOutputStream(part, code == 206).also {
                        out = it
                        if (code != 206) have = 0
                    }
                    over = n > size - have
                    if (!over) {
                        o.write(buf, 0, n)
                        have += n
                        progress(have, size)
                    }
                    !over
                }
                if (r.code == 416) part.delete()
                if (r.code != 200 && r.code != 206) throw IOException("http ${r.code}: ${a.url}")
            } finally {
                out?.close()
            }
        }
        if (over) {
            part.delete()
            throw IOException("download over size $size: ${a.url}")
        }
        val n = part.length()
        if (n != size) throw IOException("short download $n of $size")
        if (sha256(part) != want) {
            part.delete()
            throw ReleaseRefused(DAMAGED, "whole sha")
        }
        if (!part.renameTo(f)) throw IOException("rename ${f.name}")
        return f
    }

    fun clear(rel: Release) {
        val f = file(rel)
        for (s in listOf("", PART)) File(f.path + s).delete()
        f.parentFile?.delete()
    }

    private fun save(f: File, b: ByteArray) {
        dir.mkdirs()
        val tmp = File(f.path + ".tmp")
        tmp.writeBytes(b)
        if (!tmp.renameTo(f)) {
            f.delete()
            tmp.renameTo(f)
        }
    }

    companion object {
        const val URL = "https://api.github.com/repos/seilent/funePLAY/releases?per_page=10"
        const val RELEASES = "releases.json"
        const val ETAG = "releases.etag"
        const val PART = ".part"
        const val MAX_LIST = 2 shl 20
        const val MAX_APK = 64L shl 20
        const val DAMAGED = "file damaged"
        const val UNVERIFIED = "can't verify"
        const val HOUR_MS = 60L * 60 * 1000
        const val LATER = "server busy"
        const val OFFLINE = "no network"
        const val CHECK_FAILED = "check failed"
        private const val HTTP_DATE = "EEE, dd MMM yyyy HH:mm:ss zzz"

        fun failure(e: Throwable) = when (e) {
            is ReleaseOffline -> OFFLINE
            is ReleaseRefused -> e.message ?: CHECK_FAILED
            else -> CHECK_FAILED
        }

        private fun httpDate() = SimpleDateFormat(HTTP_DATE, Locale.US).apply { timeZone = TimeZone.getTimeZone("GMT") }

        private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }

        fun sha256(b: ByteArray) = hex(MessageDigest.getInstance("SHA-256").digest(b))

        fun sha256(f: File): String = f.inputStream().use { input ->
            val sha = MessageDigest.getInstance("SHA-256")
            val buf = ByteArray(65536)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                sha.update(buf, 0, n)
            }
            hex(sha.digest())
        }
    }
}
