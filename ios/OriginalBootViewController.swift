import UIKit
import UniformTypeIdentifiers

// Resource access and diagnostics are platform UI, never a substitute TEST page.
final class OriginalBootViewController: UIViewController, UIDocumentPickerDelegate {
    private let startup = RBOriginalStartup()
    private let work = DispatchQueue(label: "rb.original-startup", qos: .userInitiated)
    private var resource: URL?
    private var pendingLaunch: URL?
    private var scoped = false
    private let display = RBOriginalDisplay(frame: .zero)
    private let output = UITextView()
    private let logs = StartupDiagnostics()
    private var discoverySummary = ""
    private lazy var logsButton = UIBarButtonItem(title: "Logs", style: .plain, target: self, action: #selector(showLogs))

    private let barControls = CabinetBarControls()
    private lazy var serviceButton: UIBarButtonItem = {
        let item = UIBarButtonItem(title: "Service URL", style: .plain, target: self, action: #selector(editService))
        item.accessibilityIdentifier = "service.settings"
        return item
    }()

    @objc private func editService() {
        guard presentedViewController == nil else { return }
        cabinetPanel?.dismissPanel()
        barControls.releaseKeys()
        let panel = ServiceViewController()
        panel.lastDiscovery = discoverySummary
        if resource != nil && !running {
            panel.restart = { [weak self] in self?.retry() }
            panel.startCabinetSession = { [weak self] approved, fields in
                guard let self = self, let resource = self.resource, !self.running,
                      UIApplication.shared.applicationState == .active,
                      ServiceEndpoint().discoveryURL?.absoluteString == approved.absoluteString else { return }
                self.begin(resource, testServer: approved, cabinetIDs: fields)
            }
        }
        panel.popoverPresentationController?.barButtonItem = serviceButton
        present(panel, animated: true)
    }

    private func setBarActions(diagnostics: Bool = false) {
        let actions = diagnostics ? [retryButton, diagnosticsButton] : [retryButton]
        navigationItem.rightBarButtonItems = actions + barControls.items
    }

    private func bindBarControls() {
        let connected = cabinetPanel == nil && !cancelling && display.applicationBound && view.window != nil
        barControls.bind(connected ? display.cabinetControls : nil)
    }

    private func setHeading(_ heading: String) {
        title = "\(heading) | \(StartupDiagnostics.build)"
        let name = UILabel()
        name.text = heading
        name.font = .systemFont(ofSize: 16, weight: .semibold)
        let version = UILabel()
        version.text = StartupDiagnostics.build
        version.textColor = .secondaryLabel
        version.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
        for line in [name, version] {
            line.textAlignment = .center
            line.adjustsFontSizeToFitWidth = true
            line.minimumScaleFactor = 0.7
            line.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        }
        let stack = UIStackView(arrangedSubviews: [name, version])
        stack.axis = .vertical
        stack.isAccessibilityElement = true
        stack.accessibilityTraits = .header
        stack.accessibilityLabel = title
        navigationItem.titleView = stack
    }

    private func showStatus(_ text: String) {
        output.text = text
        logs.record(text)
    }

    @objc private func stopSharing() {
        logs.stop()
        logsButton.title = "Logs"
    }

    @objc private func showLogs() {
        barControls.releaseKeys()
        showLogPanel(nil)
    }

    private func configureLogPort() {
        let panel = UIAlertController(title: "HTTP port",
            message: "Enter 1024-65535 for a fixed port. Leave blank for automatic selection. Saving does not start sharing.",
            preferredStyle: .alert)
        panel.addTextField { [weak self] field in
            field.keyboardType = .numberPad
            field.placeholder = "Automatic"
            field.text = self?.logs.fixedPort.map { String($0) }
            field.clearButtonMode = .always
        }
        panel.addAction(UIAlertAction(title: "Cancel", style: .cancel))
        panel.addAction(UIAlertAction(title: "Save", style: .default) { [weak self, weak panel] _ in
            guard let self = self, let field = panel?.textFields?.first else { return }
            let saved = self.logs.setPort(field.text ?? "")
            DispatchQueue.main.asyncAfter(deadline: .now()+0.5) { [weak self] in
                self?.showLogPanel(saved ? nil : "Invalid port. Use 1024-65535.")
            }
        })
        present(panel, animated: true)
    }

    private func showLogPanel(_ problem: String?) {
        let detail = logs.address.map { "Open on the same Wi-Fi and refresh for updates.\n\($0)" }
            ?? "Sharing uses plain HTTP. Only enable it on trusted Wi-Fi. Anyone on this network can read the startup log while sharing is on."
        let panel = UIAlertController(title: StartupDiagnostics.build,
            message: [problem, logs.fileStatus, detail].compactMap { $0 }.joined(separator: "\n\n"),
            preferredStyle: .alert)
        if !logs.sharing {
            let port = logs.fixedPort.map { String($0) } ?? "Automatic"
            panel.addAction(UIAlertAction(title: "HTTP port - " + port, style: .default) { [weak self] _ in
                self?.configureLogPort()
            })
        }
        if logs.sharing {
            if let url = logs.address {
                panel.addAction(UIAlertAction(title: "Copy link", style: .default) { _ in UIPasteboard.general.string = url })
            }
            panel.addAction(UIAlertAction(title: "Stop sharing", style: .destructive) { [weak self] _ in self?.stopSharing() })
        } else if !logs.snapshot.isEmpty {
            panel.addAction(UIAlertAction(title: "Start HTTP sharing", style: .default) { [weak self] _ in
                self?.logsButton.title = "Starting..."
                self?.logs.start { [weak self] error in
                    self?.logsButton.title = error == nil ? "Sharing" : "Logs"
                    DispatchQueue.main.asyncAfter(deadline: .now()+0.5) { [weak self] in
                        guard let self = self, self.presentedViewController == nil,
                              self.logs.sharing || error != nil else { return }
                        self.showLogPanel(error)
                    }
                }
            })
        }
        if !logs.snapshot.isEmpty {
            panel.addAction(UIAlertAction(title: "Copy log", style: .default) { [weak self] _ in
                UIPasteboard.general.string = self?.logs.snapshot
            })
        }
        panel.addAction(UIAlertAction(title: "Close", style: .cancel))
        present(panel, animated: true)
    }
    private var cabinetPanel: CabinetPanel?
    private lazy var retryButton = UIBarButtonItem(title: "Retry", style: .plain, target: self, action: #selector(retry))
    private lazy var diagnosticsButton = UIBarButtonItem(title: "Diagnostics", style: .plain, target: self, action: #selector(toggleDiagnostics))
    private var cancelling = false
    private var running = false
    private var pendingRuntimeFailure: String?

    private func runtimeFailed(_ message: String) {
        guard !cancelling else { return }
        // The owner can unwind before the first report reaches the main queue.
        if running {
            pendingRuntimeFailure = message
            return
        }
        cabinetPanel?.dismissPanel()
        barControls.bind(nil)
        setHeading("Game stopped")
        setBarActions()
        output.isHidden = false
        output.text = message + "\n\n" + (output.text ?? "")
        output.setContentOffset(.zero, animated: false)
        logs.record(message)
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        setHeading("Original startup")
        view.backgroundColor = .black
        display.frame = view.bounds
        display.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        display.displayFraction = UserDefaults.standard.double(forKey: "displayFraction")
        view.addSubview(display)
        startup.display = display
        startup.onRuntimeFailure = { [weak self] message in self?.runtimeFailed(message) }
        startup.onServiceRefresh = { [weak self] summary, tracker, unavailable in
            guard let self = self, !self.cancelling else { return }
            let report: [String: Any] = ["discoverySummary": summary, "trackerSummary": tracker,
                                         "trackerSubmissionUnavailable": unavailable]
            self.discoverySummary = ServiceViewController.startupSummary(report)
            let entry = "NETWORK CHECK\n" + self.discoverySummary
            self.logs.record(entry)
            self.output.text = String((entry + "\n\n" + (self.output.text ?? "")).prefix(131072))
            self.output.setContentOffset(.zero, animated: false)
            if let panel = self.presentedViewController as? ServiceViewController {
                panel.lastDiscovery = self.discoverySummary
            }
        }
        let edge = UIScreenEdgePanGestureRecognizer(target: self, action: #selector(cabinetEdge(_:)))
        edge.edges = .right
        edge.delaysTouchesBegan = true
        edge.maximumNumberOfTouches = 1
        edge.cancelsTouchesInView = true
        view.addGestureRecognizer(edge)
        display.isAccessibilityElement = true
        display.accessibilityLabel = "Original game display"
        display.accessibilityCustomActions = [UIAccessibilityCustomAction(name: "Cabinet controls") { [weak self] _ in
            self?.showCabinet() ?? false
        }]
        display.onCabinetAttach = { [weak self] _ in self?.bindBarControls() }
        display.onCabinetDetach = { [weak self] in
            self?.cabinetPanel?.dismissPanel()
            self?.barControls.bind(nil)
        }
        display.onFirstGameFrame = { [weak self] in
            guard let self = self, self.running, !self.cancelling else { return }
            self.logs.record("First game frame presented")
            self.output.isHidden = true
        }
        output.isEditable = false
        output.font = .monospacedSystemFont(ofSize: 15, weight: .regular)
        output.textColor = .white
        output.backgroundColor = UIColor.black.withAlphaComponent(0.84)
        output.text = "Select the original game directory to begin startup.\n\nSwipe inward from the right edge of the game display for cabinet controls.\n\nUnrecovered services stop startup. The component harness is not started automatically."
        output.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(output)
        NSLayoutConstraint.activate([
            output.leadingAnchor.constraint(equalTo: view.safeAreaLayoutGuide.leadingAnchor, constant: 16),
            output.trailingAnchor.constraint(equalTo: view.safeAreaLayoutGuide.trailingAnchor, constant: -16),
            output.topAnchor.constraint(equalTo: view.safeAreaLayoutGuide.topAnchor, constant: 16),
            output.bottomAnchor.constraint(equalTo: view.safeAreaLayoutGuide.bottomAnchor, constant: -16)
        ])
        let folder = UIBarButtonItem(title: "Game directory", style: .plain, target: self, action: #selector(selectDirectory))
        navigationItem.leftBarButtonItems = [folder, logsButton, serviceButton]
        NotificationCenter.default.addObserver(self, selector: #selector(stopSharing),
                                               name: UIApplication.didEnterBackgroundNotification, object: nil)
        logs.onChange = { [weak self] in
            guard let self = self else { return }
            self.logsButton.title = self.logs.sharing ? "Sharing" :
                (self.logs.fileStatus.hasPrefix("Cannot") ? "Logs !" : "Logs")
        }
        setBarActions()
        retryButton.isEnabled = false
        NotificationCenter.default.addObserver(self, selector: #selector(startRestoredDirectory),
                                               name: UIApplication.didBecomeActiveNotification, object: nil)
        if let bookmark = UserDefaults.standard.data(forKey: "resourceBookmark") {
            var stale = false
            if let url = try? URL(resolvingBookmarkData: bookmark, options: [], relativeTo: nil, bookmarkDataIsStale: &stale) { pendingLaunch = url }
        }
    }
    deinit {
        startup.stop()
        if scoped { resource?.stopAccessingSecurityScopedResource() }
    }
    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        bindBarControls()
        startRestoredDirectory()
    }
    override func viewWillDisappear(_ animated: Bool) {
        cabinetPanel?.dismissPanel()
        barControls.bind(nil)
        super.viewWillDisappear(animated)
    }
    @objc private func cabinetEdge(_ gesture: UIScreenEdgePanGestureRecognizer) {
        guard gesture.state == .ended, gesture.translation(in: view).x < -24 else { return }
        _ = showCabinet()
    }
    private func showCabinet() -> Bool {
        guard cabinetPanel == nil, !cancelling, output.isHidden, display.applicationBound,
              let controls = display.cabinetControls, controls.active else { return false }
        // The sheet becomes the exclusive source until it releases its keys.
        barControls.bind(nil)
        let panel = CabinetPanel(sink: controls)
        panel.frame = view.bounds
        panel.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        panel.onDismiss = { [weak self] in
            self?.cabinetPanel = nil
            self?.bindBarControls()
            UIAccessibility.post(notification: .screenChanged, argument: self?.display)
        }
        cabinetPanel = panel
        view.addSubview(panel)
        UIAccessibility.post(notification: .screenChanged, argument: nil)
        return true
    }
    @objc private func selectDirectory() {
        guard !running else { return }
        cabinetPanel?.dismissPanel()
        barControls.releaseKeys()
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: [.folder], asCopy: false)
        picker.delegate = self
        present(picker, animated: true)
    }
    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        if let url = urls.first { begin(url) }
    }
    @objc private func toggleDiagnostics() {
        cabinetPanel?.dismissPanel()
        output.isHidden.toggle()
        diagnosticsButton.title = output.isHidden ? "Diagnostics" : "Game"
    }
    @objc private func retry() {
        cabinetPanel?.dismissPanel()
        barControls.bind(nil)
        if running {
            cancelling = true
            retryButton.isEnabled = false
            output.isHidden = false
            showStatus("Stopping startup…")
            startup.requestStop()
        } else if let resource = resource { begin(resource) }
    }
    @objc private func startRestoredDirectory() {
        guard UIApplication.shared.applicationState == .active, viewIfLoaded?.window != nil,
              presentedViewController == nil, let url = pendingLaunch else { return }
        begin(url)
    }
    private func begin(_ url: URL, testServer: URL? = nil, cabinetIDs: [String]? = nil) {
        guard !running, (testServer == nil) == (cabinetIDs == nil) else { return }
        pendingLaunch = nil
        cabinetPanel?.dismissPanel()
        barControls.bind(nil)
        running = true
        cancelling = false
        pendingRuntimeFailure = nil
        output.isHidden = false
        setHeading("Original startup")
        setBarActions()
        startup.stop()
        let accessed = url.startAccessingSecurityScopedResource()
        if scoped { resource?.stopAccessingSecurityScopedResource() }
        resource = url; scoped = accessed
        discoverySummary = ""
        startup.serviceURL = testServer ?? ServiceEndpoint().discoveryURL
        logs.begin(in: url)
        startup.onStartupCheckpoint = logs.checkpointHandler()
        if cabinetIDs != nil {
            logs.record("Cabinet test session confirmed for this launch. Player access disabled.")
        } else {
            logs.record(startup.serviceURL == nil ? "Service discovery disabled. Offline startup." :
                        "Saved Service URL selected. Anonymous discovery enabled.")
        }
        serviceButton.isEnabled = false
        navigationItem.leftBarButtonItem?.isEnabled = false
        retryButton.title = "Cancel"
        retryButton.isEnabled = true
        output.text = "Starting AVS, EA3 and the original game display…\n\nSwipe inward from the right edge of the game display for cabinet controls."
        // Strong ownership keeps security-scoped access alive until the worker
        // finishes. The bridge owns a dedicated native runtime thread: a serial
        // GCD queue alone cannot preserve the original thread-local identity.
        work.async { [self] in
            let result: Result<[String: Any], Error>
            do { result = .success(try startup.start(at: url, cabinetIDs: cabinetIDs)) }
            catch { result = .failure(error) }
            let bookmark = try? url.bookmarkData(options: .minimalBookmark, includingResourceValuesForKeys: nil, relativeTo: nil)
            DispatchQueue.main.async { [self] in
                running = false
                output.isHidden = false
                retryButton.title = "Retry"
                serviceButton.isEnabled = true
                navigationItem.leftBarButtonItem?.isEnabled = true
                retryButton.isEnabled = true
                if cancelling {
                    startup.stop()
                    showStatus("Startup cancelled. Select a directory or retry.")
                    return
                }
                if let bookmark = bookmark { UserDefaults.standard.set(bookmark, forKey: "resourceBookmark") }
                switch result {
                case .success(let state):
                    discoverySummary = ServiceViewController.startupSummary(state)
                    let trace = (state["trace"] as? [String] ?? []).joined(separator: "\n")
                    let address = state["blockedAddress"] as? String ?? "Unknown dependency"
                    let reason = state["message"] as? String ?? "Startup has not completed."
                    let avsReady = state["bootComplete"] as? Bool == true
                    let ea3Returned = state["ea3BootReturned"] as? Bool == true
                    let waiting = state["gameWaitingForInput"] as? Bool == true
                    let ready = state["gameDeviceReady"] as? Bool == true
                    let status = ready ? "Device checks complete" : waiting ? "Boot error handler" : state["failed"] as? Bool == true ? "Startup failed" :
                        (ea3Returned ? "Game entry stopped" : (avsReady ? "Launcher stopped" : "AVS startup stopped"))
                    showStatus(["\(status) at \(address)", reason, discoverySummary, trace]
                        .filter { !$0.isEmpty }.joined(separator: "\n\n"))
                    output.setContentOffset(.zero, animated: false)
                    if state["failed"] as? Bool != true, (state["gameFramesPresented"] as? NSNumber)?.intValue ?? 0 > 0 {
                        setHeading(waiting ? "Cabinet check" : "Original startup")
                        setBarActions(diagnostics: true)
                        output.isHidden = true
                        diagnosticsButton.title = "Diagnostics"
                    }
                case .failure(let error): showStatus("Startup failed\n\n\(error.localizedDescription)")
                }
                if let message = pendingRuntimeFailure {
                    pendingRuntimeFailure = nil
                    runtimeFailed(message)
                }
            }
        }
    }
}
