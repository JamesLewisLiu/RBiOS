import UIKit

// The same editor is used for an unset test destination. Opening the editor
// or saving a preference alone cannot enable the game client's network.
final class ServiceViewController: UIViewController, UITextFieldDelegate {
    private let store: ServiceEndpoint
    private let probe: ServiceProbe
    private let onResult: (String) -> Void
    private let heading = UILabel()
    private let field = UITextField()
    private let detail = UILabel()
    private let action = UIButton(type: .system)
    private let secondary = UIButton(type: .system)
    private let spinner = UIActivityIndicatorView(style: .medium)
    private var testOnAppear = false
    private var testAfterSave = false
    private var testing = false
    private var editingURL = false

    init(test: Bool, store: ServiceEndpoint = ServiceEndpoint(), probe: ServiceProbe = ServiceProbe(),
         onResult: @escaping (String) -> Void) {
        self.store = store
        self.probe = probe
        self.onResult = onResult
        testOnAppear = test && store.url != nil
        testAfterSave = test && store.url == nil
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .popover
        preferredContentSize = CGSize(width: 412, height: 330)
    }
    required init?(coder: NSCoder) { fatalError("Programmatic service panel") }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .systemBackground
        let close = UIButton(type: .system)
        close.setTitle("Close", for: .normal)
        close.addTarget(self, action: #selector(closePanel), for: .touchUpInside)
        close.heightAnchor.constraint(equalToConstant: 44).isActive = true
        heading.font = .systemFont(ofSize: 20, weight: .semibold)
        heading.adjustsFontSizeToFitWidth = true
        heading.minimumScaleFactor = 0.75
        heading.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        heading.accessibilityTraits = .header
        heading.accessibilityIdentifier = "service.heading"
        spinner.hidesWhenStopped = true
        field.borderStyle = .roundedRect
        field.autocapitalizationType = .none
        field.autocorrectionType = .no
        field.keyboardType = .URL
        field.returnKeyType = .done
        field.spellCheckingType = .no
        field.smartQuotesType = .no
        field.smartDashesType = .no
        field.clearButtonMode = .whileEditing
        field.delegate = self
        field.accessibilityLabel = "Service URL"
        field.accessibilityIdentifier = "service.url"
        field.placeholder = ServiceEndpoint.suggested
        field.heightAnchor.constraint(equalToConstant: 44).isActive = true
        field.addTarget(self, action: #selector(validate), for: .editingChanged)
        detail.numberOfLines = 0
        detail.font = .systemFont(ofSize: 15)
        detail.accessibilityIdentifier = "service.result"
        action.titleLabel?.font = .systemFont(ofSize: 17, weight: .semibold)
        action.backgroundColor = .systemBlue
        action.setTitleColor(.white, for: .normal)
        action.setTitleColor(.white.withAlphaComponent(0.55), for: .disabled)
        action.layer.cornerRadius = 10
        action.heightAnchor.constraint(equalToConstant: 46).isActive = true
        action.accessibilityIdentifier = "service.action"
        action.addTarget(self, action: #selector(performAction), for: .touchUpInside)
        secondary.addTarget(self, action: #selector(secondaryAction), for: .touchUpInside)
        secondary.accessibilityIdentifier = "service.secondary"
        secondary.heightAnchor.constraint(equalToConstant: 44).isActive = true

        let header = UIStackView(arrangedSubviews: [heading, spinner, close])
        header.spacing = 12
        let stack = UIStackView(arrangedSubviews: [header, field, detail, UIView(), action, secondary])
        stack.axis = .vertical
        stack.spacing = 8
        stack.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(stack)
        let safe = view.safeAreaLayoutGuide
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: safe.topAnchor, constant: 14),
            stack.leadingAnchor.constraint(equalTo: safe.leadingAnchor, constant: 20),
            stack.trailingAnchor.constraint(equalTo: safe.trailingAnchor, constant: -20),
            stack.bottomAnchor.constraint(equalTo: safe.bottomAnchor, constant: -12)
        ])
        if !testOnAppear { showEditor() }
        else { heading.text = "Test Service"; field.text = store.url?.absoluteString }
        NotificationCenter.default.addObserver(self, selector: #selector(cancelTest),
                                               name: UIApplication.didEnterBackgroundNotification, object: nil)
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        if testOnAppear {
            testOnAppear = false
            runTest()
        }
    }

    override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        cancelTest()
    }

    private func showEditor() {
        editingURL = true
        heading.text = "Service URL"
        field.isEnabled = true
        field.textColor = .label
        field.text = store.url?.absoluteString ?? ServiceEndpoint.suggested
        action.setTitle(testAfterSave ? "Save and test" : "Save", for: .normal)
        secondary.isHidden = store.url == nil
        secondary.setTitle("Clear saved URL", for: .normal)
        validate()
    }
    @objc private func validate() {
        let valid = ServiceEndpoint.parse(field.text ?? "") != nil
        action.isEnabled = valid
        action.backgroundColor = valid ? .systemBlue : .systemGray
        detail.textColor = valid ? .secondaryLabel : .systemRed
        if valid {
            detail.text = testAfterSave
                ? "Confirm the address to send one anonymous services.get request. No card or account is used."
                : "Enter a host and port or a full HTTP or HTTPS service URL. Saving leaves startup offline."
        } else {
            detail.text = "Enter a valid host and port or HTTP or HTTPS URL without credentials, query or fragment."
        }
    }
    func textFieldShouldReturn(_ textField: UITextField) -> Bool {
        if action.isEnabled { performAction() }
        return false
    }
    @objc private func performAction() {
        if testing { cancelTest(); return }
        if editingURL {
            guard let value = field.text, ServiceEndpoint.parse(value) != nil, store.save(value) else {
                validate()
                return
            }
            field.resignFirstResponder()
            if !testAfterSave { closePanel(); return }
            testAfterSave = false
        }
        runTest()
    }
    @objc private func secondaryAction() {
        if editingURL {
            store.save("")
            closePanel()
        } else {
            testAfterSave = false
            showEditor()
        }
    }
    private func runTest() {
        guard !testing else { return }
        guard let url = store.url else { testAfterSave = true; showEditor(); return }
        editingURL = false
        testing = true
        heading.text = "Testing service"
        field.isEnabled = false
        field.textColor = .label
        field.text = url.absoluteString
        action.setTitle("Cancel test", for: .normal)
        secondary.isHidden = true
        detail.textColor = .secondaryLabel
        detail.text = "Requesting services.get without a card or login…"
        spinner.startAnimating()
        probe.start(url: url) { [weak self] result in
            guard let self = self else { return }
            self.testing = false
            self.spinner.stopAnimating()
            self.heading.text = result.title
            self.detail.textColor = .label
            var fields = ["\(result.elapsed) ms"]
            if let code = result.http { fields.insert("HTTP \(code)", at: 0) }
            if case .network(let code) = result.outcome { fields.insert("Network error \(code)", at: 0) }
            self.detail.text = fields.joined(separator: " · ") + "\n" + result.detail
            self.action.setTitle("Test again", for: .normal)
            self.secondary.setTitle("Edit Service URL", for: .normal)
            self.secondary.isHidden = false
            self.onResult(result.summary)
        }
    }
    @objc private func cancelTest() { if testing { probe.cancel() } }
    @objc private func closePanel() {
        cancelTest()
        dismiss(animated: true)
    }
}
