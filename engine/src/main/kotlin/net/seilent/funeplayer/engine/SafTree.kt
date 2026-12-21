package net.seilent.funeplayer.engine

import android.content.ContentProviderClient
import android.content.Context
import android.content.Intent
import android.database.Cursor
import android.net.Uri
import android.os.Build
import android.os.CancellationSignal
import android.os.Environment
import android.os.OperationCanceledException
import android.os.ParcelFileDescriptor
import android.os.storage.StorageManager
import android.os.storage.StorageVolume
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import java.io.File
import java.io.FileNotFoundException
import java.io.FileOutputStream
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

enum class SafErr { Ok, Gone, Revoked, Unmounted, Io, Timeout, Taken }

enum class SafAccess { Write, ReadOnly, NoGrant }

data class SafDoc(
    val id: String,
    val name: String,
    val mime: String,
    val size: Long,
    val modifiedMs: Long,
    val flags: Int,
)

data class SafRoot(val id: Int, val uri: Uri)

data class SafVolume(val uuid: String?, val primary: Boolean, val mounted: Boolean, val readOnly: Boolean)

class SafState(val err: SafErr, val tree: String)

class SafList(val err: SafErr, val docs: List<SafDoc>)

class SafFd(val err: SafErr, val fd: ParcelFileDescriptor?)

class SafMade(val err: SafErr, val id: String)

class SafTree(
    private val context: Context,
    private val dir: File,
    private val boundMs: Long = BOUND_MS,
    private val deleteCapMs: Long = DELETE_CAP_MS,
    private val volumes: () -> List<SafVolume> = { platformVolumes(context) },
) {
    private val pool = Executors.newFixedThreadPool(POOL) { Thread(it, "fp-saf").apply { isDaemon = true } }
    private val stuck = ConcurrentHashMap<String, AtomicInteger>()
    private val calls: MutableSet<Bounded<*>> = ConcurrentHashMap.newKeySet()
    private val file = File(dir, ROOTS)
    private var next = 0
    private var entries = emptyList<SafRoot>()

    @Volatile
    private var grants = emptySet<Uri>()

    @Volatile
    private var writes = emptySet<Uri>()

    @Volatile
    private var released = false

    @Volatile
    private var vols = emptyList<SafVolume>()

    @Volatile
    private var ejected = emptySet<String>()

    init {
        load()
        refresh()
    }

    @Synchronized
    fun list(): List<SafRoot> = entries

    @Synchronized
    fun add(tree: Uri): Int {
        require(DocumentsContract.isTreeUri(tree)) { "not a tree: $tree" }
        context.contentResolver.takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        val id = entries.firstOrNull { it.uri == tree }?.id ?: next.also { save(it + 1, entries + SafRoot(it, tree)) }
        refresh()
        return id
    }

    @Synchronized
    fun remove(id: Int): Boolean {
        val root = entries.firstOrNull { it.id == id } ?: return false
        save(next, entries - root)
        val write = context.contentResolver.persistedUriPermissions.any { it.uri == root.uri && it.isWritePermission }
        val flags = if (write) Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION else Intent.FLAG_GRANT_READ_URI_PERMISSION
        runCatching { context.contentResolver.releasePersistableUriPermission(root.uri, flags) }
        refresh()
        return true
    }

    fun roots(): IntArray {
        refresh()
        return list().map { it.id }.toIntArray()
    }

    fun refresh() {
        val held = context.contentResolver.persistedUriPermissions
        grants = held.filter { it.isReadPermission }.map { it.uri }.toSet()
        writes = held.filter { it.isWritePermission }.map { it.uri }.toSet()
        vols = volumes()
    }

    @Synchronized
    fun eject(volume: String): IntArray {
        ejected = ejected + volume
        refresh()
        return on(volume)
    }

    fun cancel(volume: String) {
        for (b in calls) if (b.volume == volume) b.eject()
    }

    fun release() {
        released = true
        for (b in calls) if (b.del) b.cut(SafErr.Timeout)
    }

    @Synchronized
    fun mount(volume: String): IntArray {
        ejected = ejected - volume
        refresh()
        return on(volume)
    }

    private fun on(volume: String): IntArray = entries.filter { volumeOf(it.uri) == volume }.map { it.id }.toIntArray()

    fun state(root: Int, fresh: Boolean): SafState {
        if (fresh) refresh()
        val r = list().firstOrNull { it.id == root } ?: return SafState(SafErr.Gone, "")
        if (r.uri !in grants) return SafState(SafErr.Revoked, "")
        if (!mounted(r.uri)) return SafState(SafErr.Unmounted, "")
        return SafState(SafErr.Ok, DocumentsContract.getTreeDocumentId(r.uri))
    }

    fun access(root: Int): SafAccess {
        refresh()
        val r = list().firstOrNull { it.id == root } ?: return SafAccess.NoGrant
        if (r.uri !in writes) return SafAccess.NoGrant
        val v = volumeOf(r.uri)?.let(::vol)
        return if (v?.readOnly == true) SafAccess.ReadOnly else SafAccess.Write
    }

    fun delete(root: Int, id: String): SafErr {
        val tree = uri(root) ?: return SafErr.Gone
        val doc = DocumentsContract.buildDocumentUriUsingTree(tree, id)
        return call(tree, { it }, {}, deleteCapMs, true) {
            if (DocumentsContract.deleteDocument(context.contentResolver, doc)) SafErr.Ok else SafErr.Io
        }
    }

    fun doc(root: Int, id: String): SafList = query(root) { DocumentsContract.buildDocumentUriUsingTree(it, id) }.let {
        if (it.err == SafErr.Ok && it.docs.isEmpty()) SafList(SafErr.Gone, emptyList()) else it
    }

    fun children(root: Int, id: String): SafList = query(root) { DocumentsContract.buildChildDocumentsUriUsingTree(it, id) }

    fun open(root: Int, id: String, mode: String = "r"): SafFd {
        val tree = uri(root) ?: return SafFd(SafErr.Gone, null)
        val doc = DocumentsContract.buildDocumentUriUsingTree(tree, id)
        val authority = tree.authority.orEmpty()
        return call(tree, { SafFd(it, null) }, { f -> f.fd?.let { runCatching { it.close() } } }) { signal ->
            client(authority, SafFd(SafErr.Unmounted, null)) { c ->
                c.openFile(doc, mode, signal)?.let { SafFd(SafErr.Ok, it) } ?: SafFd(SafErr.Io, null)
            }
        }
    }

    fun create(root: Int, parent: String, name: String, dir: Boolean): SafMade {
        val tree = uri(root) ?: return SafMade(SafErr.Gone, "")
        val at = DocumentsContract.buildDocumentUriUsingTree(tree, parent)
        val mime = if (dir) Document.MIME_TYPE_DIR else FILE_MIME
        val late: (SafMade) -> Unit = { m ->
            val doc = DocumentsContract.buildDocumentUriUsingTree(tree, m.id)
            if (m.err == SafErr.Ok) runCatching { DocumentsContract.deleteDocument(context.contentResolver, doc) }
        }
        return call(tree, { SafMade(it, "") }, late) {
            val made = DocumentsContract.createDocument(context.contentResolver, at, mime, name)
                ?: return@call SafMade(SafErr.Io, "")
            if (named(made) == name) {
                SafMade(SafErr.Ok, DocumentsContract.getDocumentId(made))
            } else {
                DocumentsContract.deleteDocument(context.contentResolver, made)
                SafMade(SafErr.Taken, "")
            }
        }
    }

    fun rename(root: Int, id: String, name: String): SafMade {
        val tree = uri(root) ?: return SafMade(SafErr.Gone, "")
        val doc = DocumentsContract.buildDocumentUriUsingTree(tree, id)
        return call(tree, { SafMade(it, "") }, {}) {
            val was = named(doc)
            if (was.isEmpty()) return@call SafMade(SafErr.Io, "")
            val moved = DocumentsContract.renameDocument(context.contentResolver, doc, name)
                ?: return@call SafMade(SafErr.Io, "")
            if (named(moved) == name) {
                SafMade(SafErr.Ok, DocumentsContract.getDocumentId(moved))
            } else {
                val back = runCatching { DocumentsContract.renameDocument(context.contentResolver, moved, was) }
                    .getOrNull()
                SafMade(if (back != null) SafErr.Taken else SafErr.Io, "")
            }
        }
    }

    private fun named(doc: Uri): String = context.contentResolver.query(doc, NAME, null, null, null)
        ?.use { if (it.moveToFirst()) it.getString(0) else null }
        .orEmpty()

    private fun query(root: Int, at: (Uri) -> Uri): SafList {
        val tree = uri(root) ?: return SafList(SafErr.Gone, emptyList())
        val uri = at(tree)
        val authority = tree.authority.orEmpty()
        return call(tree, { SafList(it, emptyList()) }, {}) { signal ->
            client(authority, SafList(SafErr.Unmounted, emptyList())) { c ->
                val found = c.query(uri, PROJECTION, null, null, null, signal)
                found?.use { SafList(SafErr.Ok, rows(it)) } ?: SafList(SafErr.Gone, emptyList())
            }
        }
    }

    private fun <T> client(authority: String, none: T, use: (ContentProviderClient) -> T): T {
        val c = context.contentResolver.acquireUnstableContentProviderClient(authority) ?: return none
        return try {
            use(c)
        } finally {
            c.close()
        }
    }

    private fun <T : Any> call(
        tree: Uri,
        failed: (SafErr) -> T,
        drop: (T) -> Unit,
        ms: Long = boundMs,
        del: Boolean = false,
        body: (CancellationSignal) -> T,
    ): T {
        val volume = volumeOf(tree)
        if (volume != null && volume in ejected) return failed(SafErr.Unmounted)
        if (del && released) return failed(SafErr.Timeout)
        val count = stuck.getOrPut(tree.authority.orEmpty()) { AtomicInteger() }
        if (count.get() > 0) return failed(SafErr.Timeout)
        val bounded = Bounded(count, drop, volume, del)
        calls += bounded
        pool.execute {
            var out: T? = null
            try {
                if (bounded.begin()) {
                    out = try {
                        body(bounded.signal)
                    } catch (e: Exception) {
                        failed(err(e))
                    }
                }
            } finally {
                calls -= bounded
                bounded.end(out)
            }
        }
        if (volume != null && volume in ejected) bounded.eject()
        if (del && released) bounded.cut(SafErr.Timeout)
        return bounded.await(ms, failed, !del)
    }

    private fun rows(c: Cursor): List<SafDoc> {
        val id = c.getColumnIndex(Document.COLUMN_DOCUMENT_ID)
        val name = c.getColumnIndex(Document.COLUMN_DISPLAY_NAME)
        val mime = c.getColumnIndex(Document.COLUMN_MIME_TYPE)
        val size = c.getColumnIndex(Document.COLUMN_SIZE)
        val modified = c.getColumnIndex(Document.COLUMN_LAST_MODIFIED)
        val flags = c.getColumnIndex(Document.COLUMN_FLAGS)
        fun text(i: Int) = if (i < 0 || c.isNull(i)) null else c.getString(i)
        fun number(i: Int) = if (i < 0 || c.isNull(i)) null else c.getLong(i)
        val out = ArrayList<SafDoc>(c.count)
        while (c.moveToNext()) {
            out += SafDoc(
                text(id) ?: continue,
                text(name).orEmpty(),
                text(mime).orEmpty(),
                number(size) ?: -1L,
                number(modified) ?: 0L,
                number(flags)?.toInt() ?: 0,
            )
        }
        return out
    }

    private fun err(t: Throwable?): SafErr = when (t) {
        is SecurityException -> SafErr.Revoked
        is FileNotFoundException -> SafErr.Gone
        is OperationCanceledException -> SafErr.Timeout
        else -> SafErr.Io
    }

    private fun uri(root: Int): Uri? = list().firstOrNull { it.id == root }?.uri

    private fun mounted(tree: Uri): Boolean {
        val volume = volumeOf(tree) ?: return true
        if (volume in ejected) return false
        return vol(volume)?.mounted == true
    }

    private fun vol(volume: String): SafVolume? = vols.firstOrNull { if (volume == PRIMARY) it.primary else it.uuid.equals(volume, true) }

    private fun load() {
        if (!file.isFile) return
        val lines = file.readLines()
        next = lines.firstOrNull()?.removePrefix("next ")?.toIntOrNull() ?: 0
        entries = lines.drop(1).mapNotNull { line ->
            val cut = line.indexOf(' ')
            val id = if (cut > 0) line.substring(0, cut).toIntOrNull() else null
            if (id == null) null else SafRoot(id, Uri.parse(line.substring(cut + 1)))
        }
        next = maxOf(next, (entries.maxOfOrNull { it.id } ?: -1) + 1)
    }

    private fun save(next: Int, entries: List<SafRoot>) {
        val text = buildString {
            append("next ").append(next).append('\n')
            for (r in entries) append(r.id).append(' ').append(r.uri).append('\n')
        }
        val tmp = File.createTempFile(ROOTS, null, dir)
        FileOutputStream(tmp).use {
            it.write(text.toByteArray())
            it.fd.sync()
        }
        if (!tmp.renameTo(file)) throw IOException("$ROOTS not written")
        this.next = next
        this.entries = entries
    }

    private class Bounded<T : Any>(private val count: AtomicInteger, private val drop: (T) -> Unit, val volume: String?, val del: Boolean) {
        val signal = CancellationSignal()
        private val over = CountDownLatch(1)
        private var out: T? = null
        private var done = false
        private var abandoned = false
        private var counted = false
        private var answer: SafErr? = null

        @Synchronized
        fun begin(): Boolean = !abandoned && answer == null

        fun end(v: T?) {
            synchronized(this) {
                done = true
                if (abandoned) {
                    v?.let(drop)
                    if (counted) count.decrementAndGet()
                    counted = false
                } else {
                    out = v
                }
            }
            over.countDown()
        }

        fun eject() = cut(SafErr.Unmounted)

        fun cut(e: SafErr) {
            synchronized(this) {
                if (done) return
                if (!abandoned) {
                    answer = e
                } else if (counted) {
                    counted = false
                    count.decrementAndGet()
                }
            }
            signal.cancel()
            over.countDown()
        }

        fun await(ms: Long, failed: (SafErr) -> T, mark: Boolean): T {
            runCatching { over.await(ms, TimeUnit.MILLISECONDS) }
            synchronized(this) {
                if (done) return out ?: failed(answer ?: SafErr.Io)
                abandoned = true
                answer?.let { return failed(it) }
                if (!mark) return failed(SafErr.Timeout)
                counted = true
                count.incrementAndGet()
            }
            signal.cancel()
            return failed(SafErr.Timeout)
        }
    }

    companion object {
        const val BOUND_MS = 5_000L
        const val DELETE_CAP_MS = 60_000L
        private const val POOL = 4
        private const val ROOTS = "saf-roots"
        private const val EXTERNAL = "com.android.externalstorage.documents"
        private const val PRIMARY = "primary"
        private const val FILE_MIME = "application/octet-stream"
        private val NAME = arrayOf(Document.COLUMN_DISPLAY_NAME)
        private val PROJECTION = arrayOf(
            Document.COLUMN_DOCUMENT_ID,
            Document.COLUMN_DISPLAY_NAME,
            Document.COLUMN_MIME_TYPE,
            Document.COLUMN_SIZE,
            Document.COLUMN_LAST_MODIFIED,
            Document.COLUMN_FLAGS,
        )

        fun volumeOf(tree: Uri): String? =
            if (tree.authority != EXTERNAL) null else DocumentsContract.getTreeDocumentId(tree).substringBefore(':').lowercase()

        fun volumeOf(intent: Intent): String? {
            val v = volumeExtra(intent)
            if (v != null) return if (v.isPrimary) PRIMARY else v.uuid?.lowercase()
            val path = intent.data?.path ?: return null
            if (path == Environment.getExternalStorageDirectory().path) return PRIMARY
            return File(path).name.lowercase().takeIf { it.isNotEmpty() }
        }

        @Suppress("DEPRECATION")
        private fun volumeExtra(intent: Intent): StorageVolume? =
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                intent.getParcelableExtra(StorageVolume.EXTRA_STORAGE_VOLUME, StorageVolume::class.java)
            } else {
                intent.getParcelableExtra(StorageVolume.EXTRA_STORAGE_VOLUME)
            }

        fun platformVolumes(context: Context): List<SafVolume> =
            context.getSystemService(StorageManager::class.java).storageVolumes.map {
                SafVolume(it.uuid, it.isPrimary, it.state == Environment.MEDIA_MOUNTED || it.state == Environment.MEDIA_MOUNTED_READ_ONLY, it.state == Environment.MEDIA_MOUNTED_READ_ONLY)
            }
    }
}
